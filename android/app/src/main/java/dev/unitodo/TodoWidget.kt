package dev.unitodo

import android.app.ActivityOptions
import android.app.PendingIntent
import android.appwidget.AppWidgetManager
import android.appwidget.AppWidgetProvider
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.os.Bundle
import android.widget.RemoteViews
import java.time.Instant
import java.time.ZoneId
import java.time.format.DateTimeFormatter

private const val TOGGLE = "dev.unitodo.TOGGLE"
private const val REFRESH = "dev.unitodo.REFRESH"
private const val QUICK_ADD = "dev.unitodo.QUICK_ADD"
private val clock = DateTimeFormatter.ofPattern("HH:mm")

internal fun syncedTime(time: String): String =
    Instant.parse(time).atZone(ZoneId.systemDefault()).format(clock)

class TodoWidget : AppWidgetProvider() {
    override fun onUpdate(context: Context, manager: AppWidgetManager, ids: IntArray) {
        for (id in ids) update(context, manager, id)
        SyncWorker.schedule(context)
    }

    override fun onAppWidgetOptionsChanged(context: Context, manager: AppWidgetManager, id: Int, options: Bundle) {
        update(context, manager, id)
    }

    override fun onReceive(context: Context, intent: Intent) {
        when (intent.action) {
            TOGGLE -> {
                val taskId = intent.getStringExtra("task_id") ?: return
                val store = Store.open(context)
                runCatching { if (store.list().any { it.id == taskId && !it.done }) store.toggle(taskId) }
                updateAll(context)
                context.sendBroadcast(Intent(SYNC_STATE).setPackage(context.packageName))
                SyncWorker.request(context)
            }
            QUICK_ADD -> {
                val quickAdd = Intent(context, MainActivity::class.java)
                    .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_CLEAR_TOP or
                        Intent.FLAG_ACTIVITY_SINGLE_TOP or Intent.FLAG_ACTIVITY_NO_ANIMATION)
                    .putExtra(EXTRA_QUICK_ADD, true)
                val transitions = ActivityOptions.makeCustomAnimation(context, 0, 0)
                context.startActivity(quickAdd, transitions.toBundle())
            }
            REFRESH -> {
                updateAll(context)
                SyncWorker.request(context)
            }
            else -> super.onReceive(context, intent)
        }
    }

    companion object {
        internal fun updateAll(context: Context) {
            val manager = AppWidgetManager.getInstance(context)
            val ids = manager.getAppWidgetIds(ComponentName(context, TodoWidget::class.java))
            for (id in ids) update(context, manager, id)
        }

        private fun update(context: Context, manager: AppWidgetManager, id: Int) {
            val store = Store.open(context)
            val tasks = store.list().filterNot(Task::done)
            val pending = PendingIntent.FLAG_UPDATE_CURRENT
            val immutable = pending or PendingIntent.FLAG_IMMUTABLE
            val views = RemoteViews(context.packageName, R.layout.widget)
            views.setOnClickPendingIntent(R.id.widget_open, PendingIntent.getActivity(context, id,
                Intent(context, MainActivity::class.java).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK), immutable))
            views.setOnClickPendingIntent(R.id.widget_add, PendingIntent.getBroadcast(context, id,
                Intent(context, TodoWidget::class.java).setAction(QUICK_ADD), immutable))
            views.setOnClickPendingIntent(R.id.widget_refresh, PendingIntent.getBroadcast(context, id,
                Intent(context, TodoWidget::class.java).setAction(REFRESH), immutable))
            views.setPendingIntentTemplate(R.id.widget_list, PendingIntent.getBroadcast(context, id,
                Intent(context, TodoWidget::class.java).setAction(TOGGLE), pending or PendingIntent.FLAG_MUTABLE))
            val rows = RemoteViews.RemoteCollectionItems.Builder().setViewTypeCount(1).setHasStableIds(true)
            for (task in tasks.take(50)) {
                val row = RemoteViews(context.packageName, R.layout.widget_row)
                row.setTextViewText(R.id.title, task.title.take(240))
                row.setContentDescription(R.id.widget_check, "Complete ${task.title}")
                row.setOnClickFillInIntent(R.id.widget_check, Intent().putExtra("task_id", task.id))
                rows.addItem(java.util.UUID.fromString(task.id).mostSignificantBits, row)
            }
            views.setRemoteAdapter(R.id.widget_list, rows.build())
            views.setEmptyView(R.id.widget_list, R.id.widget_empty)
            val status = store.status()
            val time = status.syncedAt.takeIf(String::isNotEmpty)?.let(::syncedTime)
            val message = when {
                status.pending > 0 && time != null -> "${tasks.size} pending · ${status.pending} queued"
                time != null -> "${tasks.size} pending · Synced $time"
                else -> "${tasks.size} pending"
            }
            views.setTextViewText(R.id.widget_status, message)
            manager.updateAppWidget(id, views)
        }
    }
}
