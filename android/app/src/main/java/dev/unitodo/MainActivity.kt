package dev.unitodo

import android.app.Activity
import android.app.AlertDialog
import android.appwidget.AppWidgetManager
import android.content.ComponentName
import android.content.BroadcastReceiver
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.text.InputType
import android.text.TextWatcher
import android.text.Editable
import android.view.View
import android.view.ViewGroup
import android.view.WindowManager
import android.view.accessibility.AccessibilityManager
import android.view.inputmethod.EditorInfo
import android.view.inputmethod.InputMethodManager
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.PopupMenu
import android.widget.RadioGroup
import android.widget.TextView
import android.widget.Toast
import androidx.recyclerview.widget.RecyclerView
import java.io.File
import kotlin.math.roundToInt

private const val IMPORT_MARKDOWN = 1
private const val IMPORT_CONFIG = 2
private const val BACKUP = 3
private const val QUICK_ADD_VISIBLE = "quick_add_visible"
internal const val EXTRA_QUICK_ADD = "dev.unitodo.EXTRA_QUICK_ADD"

class MainActivity : Activity() {
    private val store by lazy { Store.open(this) }
    private val handler = Handler(Looper.getMainLooper())
    private lateinit var tasks: RecyclerView
    private lateinit var taskList: TaskList
    private lateinit var search: EditText
    private lateinit var filters: RadioGroup
    private lateinit var status: TextView
    private lateinit var empty: TextView
    private lateinit var add: View
    private lateinit var quickAdd: View
    private lateinit var quickTitle: EditText
    private lateinit var deleteNotice: View
    private var pendingUndo: Long? = null
    private val undoTimeout = Runnable { hideUndo() }
    private val refreshReceiver = object : BroadcastReceiver() {
        override fun onReceive(context: Context, intent: Intent) { refresh() }
    }
    private val poll = object : Runnable {
        override fun run() {
            SyncWorker.request(this@MainActivity)
            handler.postDelayed(this, 10000)
        }
    }

    override fun onCreate(state: Bundle?) {
        super.onCreate(state)
        setContentView(R.layout.activity_main)
        tasks = findViewById(R.id.tasks)
        search = findViewById(R.id.search)
        filters = findViewById(R.id.filters)
        status = findViewById(R.id.status)
        empty = findViewById(R.id.empty)
        add = findViewById(R.id.add)
        quickAdd = findViewById(R.id.quick_add)
        quickTitle = findViewById(R.id.quick_title)
        deleteNotice = findViewById(R.id.delete_notice)
        taskList = TaskList(
            tasks,
            edit = ::edit,
            toggle = { task -> localChange { store.toggle(task.id) } },
            delete = ::deleteTask,
            move = { task, neighbor, after -> localChange { store.move(task.id, neighbor.id, after) } },
            refresh = ::refresh
        )
        findViewById<View>(R.id.undo_delete).setOnClickListener {
            val expected = pendingUndo ?: return@setOnClickListener
            localChange { if (!store.undo(expected)) toast("This deletion is no longer the latest change") }
        }
        findViewById<View>(R.id.quick_cancel).setOnClickListener { hideQuickAdd() }
        findViewById<View>(R.id.quick_save).setOnClickListener { saveQuickAdd() }
        quickTitle.setOnEditorActionListener { _, action, _ ->
            if (action == EditorInfo.IME_ACTION_DONE) { saveQuickAdd(); true } else false
        }
        add.setOnClickListener { showQuickAdd() }
        findViewById<View>(R.id.menu).setOnClickListener(::mainMenu)
        filters.setOnCheckedChangeListener { _, _ ->
            refresh()
            tasks.scrollToPosition(0)
        }
        search.addTextChangedListener(object : TextWatcher {
            override fun beforeTextChanged(text: CharSequence?, start: Int, count: Int, after: Int) = Unit
            override fun onTextChanged(text: CharSequence?, start: Int, before: Int, count: Int) { refresh() }
            override fun afterTextChanged(text: Editable?) = Unit
        })
        search.setOnEditorActionListener { _, action, _ ->
            if (action != EditorInfo.IME_ACTION_SEARCH) return@setOnEditorActionListener false
            getSystemService(InputMethodManager::class.java).hideSoftInputFromWindow(search.windowToken, 0)
            search.clearFocus()
            true
        }
        if (state == null) handleQuickAddIntent(intent)
        else if (state.getBoolean(QUICK_ADD_VISIBLE, false)) showQuickAdd()
        if (Build.VERSION.SDK_INT >= 33) {
            onBackInvokedDispatcher.registerOnBackInvokedCallback(
                android.window.OnBackInvokedDispatcher.PRIORITY_DEFAULT
            ) {
                if (::quickAdd.isInitialized && quickAdd.visibility == View.VISIBLE) hideQuickAdd()
                else finish()
            }
        }
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        setIntent(intent)
        handleQuickAddIntent(intent)
    }

    override fun onSaveInstanceState(outState: Bundle) {
        super.onSaveInstanceState(outState)
        outState.putBoolean(QUICK_ADD_VISIBLE, ::quickAdd.isInitialized && quickAdd.visibility == View.VISIBLE)
    }

    @Suppress("DEPRECATION", "OVERRIDE_DEPRECATION")
    override fun onBackPressed() {
        if (::quickAdd.isInitialized && quickAdd.visibility == View.VISIBLE) hideQuickAdd()
        else super.onBackPressed()
    }

    private fun handleQuickAddIntent(intent: Intent?) {
        if (intent?.getBooleanExtra(EXTRA_QUICK_ADD, false) == true) {
            intent.removeExtra(EXTRA_QUICK_ADD)
            showQuickAdd()
        }
    }

    private fun showQuickAdd() {
        quickAdd.visibility = View.VISIBLE
        updateComposer()
        quickTitle.error = null
        quickTitle.requestFocus()
        setKeyboardState(WindowManager.LayoutParams.SOFT_INPUT_STATE_ALWAYS_VISIBLE)
        quickTitle.post {
            if (!quickTitle.hasFocus()) return@post
            getSystemService(InputMethodManager::class.java)
                .showSoftInput(quickTitle, InputMethodManager.SHOW_IMPLICIT)
        }
    }

    private fun hideQuickAdd() {
        quickTitle.setText("")
        quickTitle.error = null
        quickTitle.clearFocus()
        getSystemService(InputMethodManager::class.java).hideSoftInputFromWindow(quickTitle.windowToken, 0)
        quickAdd.visibility = View.GONE
        updateComposer()
        setKeyboardState(WindowManager.LayoutParams.SOFT_INPUT_STATE_UNSPECIFIED)
    }

    private fun setKeyboardState(state: Int) {
        val adjustment = window.attributes.softInputMode and WindowManager.LayoutParams.SOFT_INPUT_MASK_STATE.inv()
        window.setSoftInputMode(adjustment or state)
    }

    private fun updateComposer() {
        val editing = quickAdd.visibility == View.VISIBLE
        add.visibility = if (editing) View.GONE else View.VISIBLE
        val bottom = ((if (editing) 8 else 76) * resources.displayMetrics.density).roundToInt()
        tasks.setPadding(tasks.paddingLeft, tasks.paddingTop, tasks.paddingRight, bottom)
    }

    private fun saveQuickAdd() {
        val title = quickTitle.text.toString().trim()
        if (title.isEmpty()) {
            quickTitle.error = "Enter a task title"
            return
        }
        try {
            store.add(listOf(Draft(title)))
            hideUndo()
            hideQuickAdd()
            if (filters.checkedRadioButtonId == R.id.done) filters.check(R.id.pending)
            if (search.text.isNotEmpty()) search.text.clear()
            refresh()
            tasks.adapter?.itemCount?.let { count -> if (count > 0) tasks.scrollToPosition(count - 1) }
            TodoWidget.updateAll(this)
            SyncWorker.request(this)
        } catch (error: Exception) {
            quickTitle.error = error.message ?: "Could not save task"
        }
    }

    override fun onResume() {
        super.onResume()
        if (Build.VERSION.SDK_INT >= 33) registerReceiver(refreshReceiver, IntentFilter(SYNC_STATE), RECEIVER_NOT_EXPORTED)
        else {
            @Suppress("UnspecifiedRegisterReceiverFlag") registerReceiver(refreshReceiver, IntentFilter(SYNC_STATE))
        }
        refresh()
        SyncWorker.schedule(this)
        handler.post(poll)
    }

    override fun onPause() {
        handler.removeCallbacks(poll)
        unregisterReceiver(refreshReceiver)
        super.onPause()
    }

    override fun onDestroy() {
        handler.removeCallbacks(undoTimeout)
        super.onDestroy()
    }

    private fun refresh() {
        if (taskList.isDragging) return
        val filter = filters.checkedRadioButtonId
        val needle = search.text.toString().trim()
        val visible = store.list().filter { task ->
            val stateMatches = filter == R.id.all || task.done == (filter == R.id.done)
            stateMatches && when {
                needle.startsWith("#") -> task.tags.any { it.equals(needle.drop(1), true) }
                needle.isEmpty() -> true
                else -> task.title.contains(needle, true) || task.note.contains(needle, true) ||
                    task.tags.any { it.contains(needle, true) }
            }
        }
        taskList.submit(visible)
        empty.visibility = if (visible.isEmpty()) View.VISIBLE else View.GONE
        empty.text = if (needle.isEmpty()) "No tasks here" else "No matching tasks"
        val info = store.status()
        val configured = !runCatching { Config.load(this).url }.getOrNull().isNullOrEmpty()
        val issue = getSharedPreferences("sync_status", MODE_PRIVATE).getString("error", null)
        val sync = when {
            !configured -> "Local"
            issue != null -> "Sync failed"
            info.pending > 0 -> "${info.pending} queued"
            info.syncedAt.isNotEmpty() -> "Synced ${syncedTime(info.syncedAt)}"
            else -> "Ready to sync"
        }
        status.text = sync
        status.contentDescription = "Sync status. $sync"
        status.setOnClickListener { if (configured) toast(issue ?: "Sync requested"); SyncWorker.request(this) }
    }

    private fun toast(text: String) = Toast.makeText(this, text, Toast.LENGTH_SHORT).show()

    private fun localChange(work: () -> Unit) {
        try {
            hideUndo()
            work()
            refresh()
            TodoWidget.updateAll(this)
            SyncWorker.request(this)
        } catch (error: Exception) {
            toast(error.message ?: "Could not save task")
            runCatching { refresh() }
        }
    }

    private fun deleteTask(task: Task) = localChange {
        val seq = store.delete(task.id) ?: return@localChange
        pendingUndo = seq
        deleteNotice.visibility = View.VISIBLE
        val timeout = getSystemService(AccessibilityManager::class.java).getRecommendedTimeoutMillis(
            6000, AccessibilityManager.FLAG_CONTENT_TEXT or AccessibilityManager.FLAG_CONTENT_CONTROLS
        )
        handler.postDelayed(undoTimeout, timeout.toLong())
    }

    private fun hideUndo() {
        handler.removeCallbacks(undoTimeout)
        pendingUndo = null
        deleteNotice.visibility = View.GONE
    }

    private fun copy(rows: List<Task>) {
        if (rows.isEmpty()) { toast("No tasks to copy"); return }
        getSystemService(ClipboardManager::class.java).setPrimaryClip(ClipData.newPlainText("UniTodo Markdown", markdown(rows)))
        if (Build.VERSION.SDK_INT < 33) toast("Copied ${rows.size} tasks")
    }

    private fun menu(anchor: View, vararg actions: Pair<String, () -> Unit>) {
        PopupMenu(this, anchor).apply {
            actions.forEachIndexed { index, item -> menu.add(0, index, index, item.first) }
            setOnMenuItemClickListener { actions[it.itemId].second(); true }
            show()
        }
    }

    private fun mainMenu(anchor: View) {
        val actions = arrayOf<Pair<String, () -> Unit>>(
            "Copy all Markdown" to { copy(store.list()) },
            "Import Markdown text" to { importMarkdownText() },
            "Import Markdown file" to { openFile(IMPORT_MARKDOWN) },
            "Undo" to { localChange { if (!store.undo()) toast("Nothing to undo") } },
            "Back up SQLite" to {
                @Suppress("DEPRECATION")
                startActivityForResult(Intent(Intent.ACTION_CREATE_DOCUMENT).setType("application/x-sqlite3")
                    .addCategory(Intent.CATEGORY_OPENABLE).putExtra(Intent.EXTRA_TITLE, "unitodo-backup.sqlite3"), BACKUP)
            },
            "Add home widget" to {
                val manager = AppWidgetManager.getInstance(this)
                if (!manager.isRequestPinAppWidgetSupported ||
                    !manager.requestPinAppWidget(ComponentName(this, TodoWidget::class.java), null, null)) {
                    toast("Add UniTodo from your launcher’s widget picker")
                }
            },
            "Sync now" to { SyncWorker.request(this); toast("Sync requested") },
            "Sync settings" to { syncSettings() },
            "Import sync settings" to { openFile(IMPORT_CONFIG) }
        )
        menu(anchor, *actions)
    }

    private fun form(): LinearLayout = LinearLayout(this).apply {
        orientation = LinearLayout.VERTICAL
        val inset = (20 * resources.displayMetrics.density).toInt()
        setPadding(inset, inset / 2, inset, 0)
    }

    private fun field(parent: LinearLayout, hint: String, value: String, type: Int = InputType.TYPE_CLASS_TEXT): EditText {
        return EditText(this).apply {
            this.hint = hint
            inputType = type
            setText(value)
            parent.addView(this, LinearLayout.LayoutParams(-1, -2))
        }
    }

    private fun importMarkdownText() {
        val form = form()
        val editor = field(form, "- [ ] Task\n- [x] Completed task", "",
            InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_FLAG_MULTI_LINE
                or InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS)
        editor.minLines = 5
        editor.maxLines = 9
        editor.gravity = android.view.Gravity.TOP or android.view.Gravity.START

        val dialog = AlertDialog.Builder(this).setTitle("Import Markdown text").setView(form)
            .setNeutralButton("Paste", null)
            .setNegativeButton("Cancel", null)
            .setPositiveButton("Import", null).show()

        dialog.getButton(AlertDialog.BUTTON_NEUTRAL).setOnClickListener {
            val clip = getSystemService(ClipboardManager::class.java).primaryClip
            val text = clip?.takeIf { it.itemCount > 0 }?.getItemAt(0)?.text?.toString()
            if (text.isNullOrEmpty()) {
                editor.error = "The clipboard has no text"
                return@setOnClickListener
            }
            val start = editor.selectionStart.coerceAtLeast(0)
            val end = editor.selectionEnd.coerceAtLeast(0)
            editor.text.replace(minOf(start, end), maxOf(start, end), text)
        }

        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener {
            val text = editor.text.toString()
            if (text.toByteArray().size > BODY_LIMIT) {
                editor.error = "Markdown is too large"
                return@setOnClickListener
            }
            val drafts = importMarkdown(text)
            if (drafts.isEmpty()) {
                editor.error = "Enter Markdown task checkboxes such as - [ ] Task"
                return@setOnClickListener
            }
            localChange {
                store.add(drafts)
                dialog.dismiss()
                toast("Imported ${drafts.size} tasks")
            }
        }
    }

    private fun edit(task: Task) {
        val form = form()
        val title = field(form, "Task title", task.title)
        val note = field(form, "Note", task.note, InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_FLAG_MULTI_LINE)
        val tags = field(form, "Comma-separated tags", task.tags.joinToString(", "))
        val dialog = AlertDialog.Builder(this).setTitle("Task details").setView(form)
            .setNeutralButton("Copy Markdown", null)
            .setNegativeButton("Cancel", null).setPositiveButton("Save", null).show()
        dialog.getButton(AlertDialog.BUTTON_NEUTRAL).setOnClickListener { copy(listOf(task)) }
        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener {
            try {
                store.edit(task, title.text.toString(), note.text.toString(), tags.text.toString())
                dialog.dismiss()
                localChange {}
            } catch (error: Exception) {
                title.error = error.message
            }
        }
    }

    private fun syncSettings() {
        val config = runCatching { Config.load(this) }.getOrDefault(Config())
        val form = form()
        val url = field(form, "HTTPS server URL", config.url, InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_URI)
        val token = field(form, "Sync token", config.token, InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_PASSWORD)
        if (config.ca.isNotEmpty()) form.addView(TextView(this).apply { text = "Private CA configured" })
        val dialog = AlertDialog.Builder(this).setTitle("Sync settings").setView(form)
            .setNegativeButton("Cancel", null).setPositiveButton("Save", null).show()
        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener {
            try {
                Config(url.text.toString(), token.text.toString(), config.ca).save(this)
                getSharedPreferences("sync_status", MODE_PRIVATE).edit().remove("error").apply()
                SyncWorker.schedule(this)
                SyncWorker.request(this)
                refresh()
                dialog.dismiss()
            } catch (error: Exception) {
                url.error = error.message
            }
        }
    }

    @Suppress("DEPRECATION")
    private fun openFile(code: Int) {
        startActivityForResult(Intent(Intent.ACTION_OPEN_DOCUMENT).setType("*/*")
            .addCategory(Intent.CATEGORY_OPENABLE), code)
    }

    @Deprecated("Android platform document picker callback")
    override fun onActivityResult(code: Int, result: Int, data: Intent?) {
        super.onActivityResult(code, result, data)
        val uri = data?.data ?: return
        if (result != RESULT_OK) return
        localChange {
            when (code) {
                IMPORT_MARKDOWN -> {
                    val text = contentResolver.openInputStream(uri)?.use { it.readLimited(BODY_LIMIT) }
                        ?: error("Could not open Markdown")
                    val drafts = importMarkdown(text)
                    store.add(drafts)
                    toast("Imported ${drafts.size} tasks")
                }
                IMPORT_CONFIG -> {
                    val text = contentResolver.openInputStream(uri)?.use { it.readLimited(256 * 1024) }
                        ?: error("Could not open sync settings")
                    Config.parse(text).save(this)
                    SyncWorker.schedule(this)
                    toast("Sync settings saved")
                }
                BACKUP -> {
                    val file = File.createTempFile("unitodo", ".sqlite3", cacheDir)
                    try {
                        store.backup(file.path)
                        val output = contentResolver.openOutputStream(uri) ?: error("Could not write backup")
                        output.use { target -> file.inputStream().use { it.copyTo(target) } }
                        toast("Backup saved")
                    } finally { file.delete() }
                }
            }
        }
    }
}
