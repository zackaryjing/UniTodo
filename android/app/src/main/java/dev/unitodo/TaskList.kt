package dev.unitodo

import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Typeface
import android.os.Bundle
import android.view.HapticFeedbackConstants
import android.view.LayoutInflater
import android.view.MotionEvent
import android.view.View
import android.view.ViewGroup
import android.view.accessibility.AccessibilityNodeInfo
import android.widget.CheckBox
import android.widget.TextView
import androidx.recyclerview.widget.DiffUtil
import androidx.recyclerview.widget.ItemTouchHelper
import androidx.recyclerview.widget.LinearLayoutManager
import androidx.recyclerview.widget.RecyclerView
import java.util.UUID
import kotlin.math.abs

internal class TaskList(
    private val view: RecyclerView,
    private val edit: (Task) -> Unit,
    private val toggle: (Task) -> Unit,
    private val delete: (Task) -> Unit,
    private val move: (Task, Task, Boolean) -> Unit,
    private val refresh: () -> Unit
) {
    private class Row(item: View) : RecyclerView.ViewHolder(item) {
        val check = item.findViewById<CheckBox>(R.id.task_check)
        val body = item.findViewById<View>(R.id.task_body)
        val title = item.findViewById<TextView>(R.id.title)
        val tags = item.findViewById<TextView>(R.id.tags)
        val handle = item.findViewById<View>(R.id.drag_handle)
    }

    private data class Drag(val row: RecyclerView.ViewHolder, val task: Task, val start: Int)

    private var rows = mutableListOf<Task>()
    private var drag: Drag? = null
    val isDragging: Boolean get() = drag != null

    private val textColor = view.context.getColor(R.color.text)
    private val completeColor = view.context.getColor(R.color.swipe_complete)
    private val deleteColor = view.context.getColor(R.color.swipe_delete)
    private val density = view.resources.displayMetrics.density
    private val paint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        textSize = android.util.TypedValue.applyDimension(
            android.util.TypedValue.COMPLEX_UNIT_SP, 14f, view.resources.displayMetrics
        )
        typeface = Typeface.DEFAULT_BOLD
    }

    private val adapter = object : RecyclerView.Adapter<Row>() {
        init { setHasStableIds(true) }

        override fun getItemCount() = rows.size
        override fun getItemId(position: Int) = UUID.fromString(rows[position].id).mostSignificantBits

        override fun onCreateViewHolder(parent: ViewGroup, viewType: Int): Row {
            val row = Row(LayoutInflater.from(parent.context).inflate(R.layout.task, parent, false))
            row.body.setOnClickListener { rows.getOrNull(row.bindingAdapterPosition)?.let(edit) }
            row.check.setOnClickListener { rows.getOrNull(row.bindingAdapterPosition)?.let(toggle) }
            row.handle.setOnTouchListener { handle, event ->
                when (event.actionMasked) {
                    MotionEvent.ACTION_DOWN -> touch.startDrag(row)
                    MotionEvent.ACTION_UP -> handle.performClick()
                }
                true
            }
            row.body.accessibilityDelegate = object : View.AccessibilityDelegate() {
                override fun onInitializeAccessibilityNodeInfo(host: View, info: AccessibilityNodeInfo) {
                    super.onInitializeAccessibilityNodeInfo(host, info)
                    val index = row.bindingAdapterPosition
                    if (index !in rows.indices) return
                    if (index > 0) info.addAction(AccessibilityNodeInfo.AccessibilityAction(R.id.action_move_up, "Move up"))
                    if (index < rows.lastIndex) info.addAction(AccessibilityNodeInfo.AccessibilityAction(R.id.action_move_down, "Move down"))
                    info.addAction(AccessibilityNodeInfo.AccessibilityAction(R.id.action_delete_task, "Delete"))
                }

                override fun performAccessibilityAction(host: View, action: Int, arguments: Bundle?): Boolean {
                    val index = row.bindingAdapterPosition
                    val task = rows.getOrNull(index) ?: return false
                    when (action) {
                        R.id.action_move_up -> rows.getOrNull(index - 1)?.let { move(task, it, false) } ?: return false
                        R.id.action_move_down -> rows.getOrNull(index + 1)?.let { move(task, it, true) } ?: return false
                        R.id.action_delete_task -> delete(task)
                        else -> return super.performAccessibilityAction(host, action, arguments)
                    }
                    return true
                }
            }
            return row
        }

        override fun onBindViewHolder(row: Row, position: Int) {
            val task = rows[position]
            row.title.text = task.title
            row.title.paintFlags = if (task.done) row.title.paintFlags or Paint.STRIKE_THRU_TEXT_FLAG
                else row.title.paintFlags and Paint.STRIKE_THRU_TEXT_FLAG.inv()
            val tags = task.tags
            row.tags.text = tags.joinToString("   ") { "#$it" }
            row.tags.visibility = if (tags.isEmpty()) View.GONE else View.VISIBLE
            row.check.isChecked = task.done
            row.check.contentDescription = (if (task.done) "Mark pending " else "Complete ") + task.title
        }
    }

    private val touch: ItemTouchHelper = ItemTouchHelper(object : ItemTouchHelper.SimpleCallback(
        ItemTouchHelper.UP or ItemTouchHelper.DOWN,
        ItemTouchHelper.LEFT or ItemTouchHelper.RIGHT
    ) {
        override fun isLongPressDragEnabled() = false

        override fun onSelectedChanged(holder: RecyclerView.ViewHolder?, actionState: Int) {
            super.onSelectedChanged(holder, actionState)
            if (holder != null && actionState == ItemTouchHelper.ACTION_STATE_DRAG) {
                val start = holder.bindingAdapterPosition
                val task = rows.getOrNull(start) ?: return
                drag = Drag(holder, task, start)
                holder.itemView.performHapticFeedback(HapticFeedbackConstants.LONG_PRESS)
            }
        }

        override fun onMove(list: RecyclerView, holder: RecyclerView.ViewHolder, target: RecyclerView.ViewHolder): Boolean {
            val from = holder.bindingAdapterPosition
            val to = target.bindingAdapterPosition
            if (from !in rows.indices || to !in rows.indices || from == to) return false
            rows.add(to, rows.removeAt(from))
            adapter.notifyItemMoved(from, to)
            return true
        }

        override fun clearView(list: RecyclerView, holder: RecyclerView.ViewHolder) {
            super.clearView(list, holder)
            val active = drag?.takeIf { it.row == holder } ?: return
            val destination = rows.indexOfFirst { it.id == active.task.id }
            val after = destination > active.start
            val neighbor = rows.getOrNull(if (after) destination - 1 else destination + 1)
            // clearView can be called while RecyclerView is still computing its layout.
            view.post {
                if (drag != active) return@post
                drag = null
                if (!view.isAttachedToWindow) return@post
                if (destination >= 0 && destination != active.start && neighbor != null) move(active.task, neighbor, after)
                else refresh()
            }
        }

        override fun onSwiped(holder: RecyclerView.ViewHolder, direction: Int) {
            val position = holder.bindingAdapterPosition
            val task = rows.getOrNull(position) ?: return
            adapter.notifyItemChanged(position)
            if (direction == ItemTouchHelper.LEFT) delete(task) else toggle(task)
        }

        override fun onChildDraw(
            c: Canvas, list: RecyclerView, holder: RecyclerView.ViewHolder,
            dX: Float, dY: Float, actionState: Int, isCurrentlyActive: Boolean
        ) {
            if (actionState == ItemTouchHelper.ACTION_STATE_SWIPE && dX != 0f) {
                val item = holder.itemView
                val right = dX > 0f
                val label = when {
                    !right -> "Delete"
                    rows.getOrNull(holder.bindingAdapterPosition)?.done == true -> "Reopen"
                    else -> "Complete"
                }
                val left = item.left.toFloat()
                val top = item.top.toFloat()
                val end = item.right.toFloat()
                val bottom = item.bottom.toFloat()
                val revealedWidth = abs(dX).coerceAtMost(end - left)
                val revealedLeft = if (right) left else end - revealedWidth
                val radius = 10 * density
                paint.color = if (right) completeColor else deleteColor
                c.drawRoundRect(revealedLeft, top, revealedLeft + revealedWidth, bottom, radius, radius, paint)
                val width = paint.measureText(label)
                if (revealedWidth >= width + 24 * density) {
                    paint.color = textColor
                    val x = if (right) left + 16 * density else end - width - 16 * density
                    c.drawText(label, x, (top + bottom - paint.ascent() - paint.descent()) / 2, paint)
                }
            }
            super.onChildDraw(c, list, holder, dX, dY, actionState, isCurrentlyActive)
        }
    })

    init {
        view.layoutManager = LinearLayoutManager(view.context)
        view.adapter = adapter
        touch.attachToRecyclerView(view)
    }

    fun submit(next: List<Task>) {
        val previous = rows
        val changes = DiffUtil.calculateDiff(object : DiffUtil.Callback() {
            override fun getOldListSize() = previous.size
            override fun getNewListSize() = next.size
            override fun areItemsTheSame(old: Int, new: Int) = previous[old].id == next[new].id
            override fun areContentsTheSame(old: Int, new: Int): Boolean {
                val a = previous[old]
                val b = next[new]
                return a.title == b.title && a.done == b.done && a.tags == b.tags
            }
        })
        rows = next.toMutableList()
        changes.dispatchUpdatesTo(adapter)
    }
}
