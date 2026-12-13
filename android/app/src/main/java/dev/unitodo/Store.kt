package dev.unitodo

import android.content.ContentValues
import android.content.Context
import android.database.sqlite.SQLiteDatabase
import android.database.sqlite.SQLiteOpenHelper
import org.json.JSONArray
import org.json.JSONObject
import java.time.Instant
import java.time.format.DateTimeFormatterBuilder
import java.util.UUID

private const val STEP = 1024L
private const val POSITION_LIMIT = 1L shl 52
internal const val BATCH = 100
internal const val BODY_LIMIT = 12 * 1024 * 1024
private val timestampFormatter = DateTimeFormatterBuilder().appendInstant(3).toFormatter()
internal fun now(): String = timestampFormatter.format(Instant.now())
private fun id(): String = UUID.randomUUID().toString()
internal fun fields(vararg entries: Pair<String, Any?>): JSONObject = JSONObject().apply {
    for ((name, value) in entries) put(name, value ?: JSONObject.NULL)
}
internal fun objects(array: JSONArray): List<JSONObject> =
    (0 until array.length()).map { array.getJSONObject(it) }

internal data class Draft(val title: String, val done: Boolean = false)

internal class Task(val body: JSONObject) {
    val id: String get() = body.getString("id")
    val title: String get() = body.getString("title")
    val done: Boolean get() = body.getBoolean("completed")
    val note: String get() = body.getString("note")
    val tags: List<String> get() = body.getJSONArray("tags").let { tags ->
        (0 until tags.length()).map { tags.getString(it) }
    }
    val position: Long get() = body.getLong("position")
    val revision: Long get() = body.getLong("revision")
    val deleted: Boolean get() = !body.isNull("deleted_at")

    fun patched(taskId: String, time: String, patch: JSONObject): Task {
        if (deleted && (!patch.has("deleted_at") || !patch.isNull("deleted_at"))) return this
        val result = JSONObject(body.toString())
        for (name in patch.keys()) result.put(name, patch.get(name))
        result.put("id", taskId)
        result.put("updated_at", time)
        return Task(result)
    }

    companion object {
        fun empty(taskId: String) = Task(fields(
            "id" to taskId, "title" to "", "completed" to false, "note" to "",
            "tags" to JSONArray(), "position" to 0L, "created_at" to "", "updated_at" to "",
            "completed_at" to null, "deleted_at" to null, "revision" to 0L
        ))
    }
}

internal data class LocalStatus(val server: String, val cursor: Long, val pending: Long, val syncedAt: String)
internal data class Request(val server: String, val cursor: Long, val ops: List<JSONObject>) {
    fun json() = fields("version" to 1, "server_id" to server, "since" to cursor, "operations" to JSONArray(ops))
}

internal class Store private constructor(context: Context) :
    SQLiteOpenHelper(context, "tasks.sqlite3", null, 1) {

    override fun onCreate(db: SQLiteDatabase) {
        db.execSQL("CREATE TABLE meta(key TEXT PRIMARY KEY, value TEXT NOT NULL)")
        db.execSQL("CREATE TABLE tasks(id TEXT PRIMARY KEY, body TEXT NOT NULL, deleted INTEGER NOT NULL)")
        db.execSQL("CREATE TABLE outbox(seq INTEGER PRIMARY KEY AUTOINCREMENT, id TEXT NOT NULL UNIQUE, task_id TEXT NOT NULL, at TEXT NOT NULL, patch TEXT NOT NULL)")
        db.execSQL("CREATE INDEX outbox_task ON outbox(task_id, seq)")
        db.execSQL("CREATE TABLE history(seq INTEGER PRIMARY KEY AUTOINCREMENT, inverse TEXT NOT NULL)")
    }

    override fun onUpgrade(db: SQLiteDatabase, oldVersion: Int, newVersion: Int) = Unit

    private fun <T> transaction(work: (SQLiteDatabase) -> T): T {
        val db = writableDatabase
        db.beginTransactionNonExclusive()
        try {
            val result = work(db)
            db.setTransactionSuccessful()
            return result
        } finally {
            db.endTransaction()
        }
    }

    private fun rows(db: SQLiteDatabase): List<Task> {
        return db.rawQuery("SELECT body FROM tasks WHERE deleted=0", null).use { cursor ->
            buildList {
                while (cursor.moveToNext()) add(Task(JSONObject(cursor.getString(0))))
            }.sortedWith(compareBy(Task::position, Task::id))
        }
    }

    fun list(): List<Task> = rows(readableDatabase)

    private fun find(db: SQLiteDatabase, taskId: String): Task? {
        return db.rawQuery("SELECT body FROM tasks WHERE id=?", arrayOf(taskId)).use { cursor ->
            if (cursor.moveToFirst()) Task(JSONObject(cursor.getString(0))) else null
        }
    }

    private fun put(db: SQLiteDatabase, task: Task) {
        val values = ContentValues().apply {
            put("id", task.id)
            put("body", task.body.toString())
            put("deleted", if (task.deleted) 1 else 0)
        }
        db.insertWithOnConflict("tasks", null, values, SQLiteDatabase.CONFLICT_REPLACE).also {
            check(it != -1L) { "Could not save task" }
        }
    }

    private fun queue(db: SQLiteDatabase, task: Task, patch: JSONObject, time: String) {
        val updated = task.patched(task.id, time, patch)
        put(db, updated)
        db.execSQL("INSERT INTO outbox(id,task_id,at,patch) VALUES(?,?,?,?)",
            arrayOf(id(), task.id, time, patch.toString()))
    }

    private fun change(db: SQLiteDatabase, task: Task, patch: JSONObject, time: String, history: JSONArray) {
        val updated = task.patched(task.id, time, patch)
        val inverse = JSONObject()
        for (name in patch.keys()) {
            val before = task.body.get(name)
            if (before.toString() != updated.body.get(name).toString()) inverse.put(name, before)
        }
        if (inverse.length() == 0) return
        if (patch.has("completed")) {
            inverse.put("completed", task.done)
            inverse.put("completed_at", task.body.get("completed_at"))
        }
        history.put(fields("id" to task.id, "patch" to inverse))
        queue(db, task, patch, time)
    }

    private fun saveHistory(db: SQLiteDatabase, history: JSONArray): Long? {
        if (history.length() == 0) return null
        val seq = db.insertOrThrow("history", null, ContentValues().apply { put("inverse", history.toString()) })
        db.execSQL("DELETE FROM history WHERE seq <= (SELECT MAX(seq)-100 FROM history)")
        return seq
    }

    private fun normalizeTitle(title: String): String {
        val value = title.trim()
        require(value.isNotEmpty()) { "Enter a task title" }
        require(value.toByteArray().size <= 4096 && value.none { it == '\r' || it == '\n' || it == '\u0000' }) {
            "The title must fit on one line and be under 4096 bytes"
        }
        return value
    }

    fun add(drafts: List<Draft>) {
        require(drafts.size <= 10000) { "Import up to 10000 tasks at a time" }
        if (drafts.isEmpty()) return
        transaction { db ->
            val time = now()
            val history = JSONArray()
            val tasks = rows(db)
            var position = tasks.lastOrNull()?.position ?: 0L
            if (position + STEP * drafts.size > POSITION_LIMIT) {
                tasks.forEachIndexed { index, task -> change(db, task, fields("position" to STEP * (index + 1)), time, history) }
                position = STEP * tasks.size
            }
            for (draft in drafts) {
                position += STEP
                val taskId = id()
                queue(db, Task.empty(taskId), fields(
                    "title" to normalizeTitle(draft.title), "created_at" to time, "position" to position,
                    "completed" to draft.done, "completed_at" to if (draft.done) time else null
                ), time)
                history.put(fields("id" to taskId, "patch" to fields("deleted_at" to time)))
            }
            saveHistory(db, history)
        }
    }

    private fun mutate(taskId: String, patch: (Task, String) -> JSONObject): Long? = transaction { db ->
        val task = find(db, taskId)?.takeUnless { it.deleted } ?: error("The selected task was removed")
        val history = JSONArray()
        val time = now()
        change(db, task, patch(task, time), time, history)
        saveHistory(db, history)
    }

    fun toggle(taskId: String) = mutate(taskId) { task, time ->
        fields("completed" to !task.done, "completed_at" to if (task.done) null else time)
    }

    fun delete(taskId: String) = mutate(taskId) { _, time -> fields("deleted_at" to time) }

    fun edit(original: Task, title: String, note: String, enteredTags: String) {
        val normalized = normalizeTitle(title)
        require(note.toByteArray().size <= 16384 && '\u0000' !in note) { "Note exceeds 16384 bytes" }
        // Preserve tags containing commas when the tag field was left as displayed.
        val tags = if (enteredTags == original.tags.joinToString(", ")) original.tags else
            enteredTags.split(',').map(String::trim).filter(String::isNotEmpty).distinct()
        require(tags.size <= 24 && tags.all { it.toByteArray().size <= 64 && it.none { ch -> ch == '\n' || ch == '\r' || ch == '\u0000' } }) {
            "Use at most 24 tags of up to 64 bytes each"
        }
        mutate(original.id) { _, _ ->
            JSONObject().apply {
                if (normalized != original.title) put("title", normalized)
                if (note != original.note) put("note", note)
                if (tags != original.tags) put("tags", JSONArray(tags))
            }
        }
    }

    fun move(taskId: String, neighbor: String, after: Boolean) {
        if (taskId == neighbor) return
        transaction { db ->
            val ordered = rows(db).toMutableList()
            val start = ordered.indexOfFirst { it.id == taskId }
            check(start >= 0) { "The selected task was removed" }
            val task = ordered.removeAt(start)
            val anchor = ordered.indexOfFirst { it.id == neighbor }
            check(anchor >= 0) { "The neighboring task was removed" }
            val destination = if (after) anchor + 1 else anchor
            if (destination == start) return@transaction

            val time = now()
            val history = JSONArray()
            val lower = ordered.getOrNull(destination - 1)?.position ?: -POSITION_LIMIT
            val upper = ordered.getOrNull(destination)?.position ?: POSITION_LIMIT
            if (upper - lower <= 1) {
                ordered.add(destination, task)
                ordered.forEachIndexed { index, item ->
                    change(db, item, fields("position" to STEP * (index + 1)), time, history)
                }
            } else {
                val position = when (destination) {
                    0 -> maxOf(lower + 1, upper - STEP)
                    ordered.size -> minOf(upper - 1, lower + STEP)
                    else -> lower + (upper - lower) / 2
                }
                change(db, task, fields("position" to position), time, history)
            }
            saveHistory(db, history)
        }
    }

    fun undo(expected: Long? = null): Boolean = transaction { db ->
        val latest = db.rawQuery("SELECT seq,inverse FROM history ORDER BY seq DESC LIMIT 1", null).use {
            if (it.moveToFirst()) it.getLong(0) to JSONArray(it.getString(1)) else null
        } ?: return@transaction false
        if (expected != null && expected != latest.first) return@transaction false
        val time = now()
        for (inverse in objects(latest.second).asReversed()) {
            val task = find(db, inverse.getString("id")) ?: continue
            val patch = inverse.getJSONObject("patch")
            if (patch.has("deleted_at") && !patch.isNull("deleted_at")) patch.put("deleted_at", time)
            change(db, task, patch, time, JSONArray())
        }
        db.execSQL("DELETE FROM history WHERE seq=?", arrayOf(latest.first))
        true
    }

    fun backup(path: String) {
        readableDatabase.execSQL("VACUUM INTO ?", arrayOf(path))
    }

    private fun meta(db: SQLiteDatabase, name: String, fallback: String = ""): String {
        return db.rawQuery("SELECT value FROM meta WHERE key=?", arrayOf(name)).use {
            if (it.moveToFirst()) it.getString(0) else fallback
        }
    }

    private fun setMeta(db: SQLiteDatabase, key: String, value: String) {
        db.execSQL("INSERT OR REPLACE INTO meta VALUES(?,?)", arrayOf(key, value))
    }

    fun status(): LocalStatus {
        val db = readableDatabase
        val queued = db.rawQuery("SELECT COUNT(*) FROM outbox", null).use {
            it.moveToFirst()
            it.getLong(0)
        }
        return LocalStatus(meta(db, "server_id"), meta(db, "cursor", "0").toLong(), queued, meta(db, "synced_at"))
    }

    fun snapshot(): Request = transaction { db ->
        val ops = db.rawQuery("SELECT id,task_id,at,patch FROM outbox ORDER BY seq LIMIT $BATCH", null).use {
            buildList {
                while (it.moveToNext()) add(fields(
                    "id" to it.getString(0), "task_id" to it.getString(1), "at" to it.getString(2),
                    "patch" to JSONObject(it.getString(3))
                ))
            }
        }
        Request(meta(db, "server_id"), meta(db, "cursor", "0").toLong(), ops)
    }

    fun accept(request: Request, reply: JSONObject): Boolean = transaction { db ->
        val cursor = reply.getLong("cursor")
        val server = reply.getString("server_id")
        val more = reply.getBoolean("more")
        require(reply.getInt("version") == 1 && UUID.fromString(server).toString() == server)
        require(request.server.isEmpty() || request.server == server)
        require(cursor >= request.cursor && (!more || cursor > request.cursor))
        val changes = objects(reply.getJSONArray("changes")).map(::Task)
        val applied = objects(reply.getJSONArray("applied")).map(::Task)
        require(changes.size <= BATCH && applied.size <= BATCH)
        var previous = request.cursor
        for (task in changes) {
            require(task.revision > previous && task.revision <= cursor)
            previous = task.revision
        }
        require(!more || previous == cursor)
        val expected = request.ops.map { it.getString("task_id") }.toMutableSet()
        for (task in applied) require(task.revision > 0 && expected.remove(task.id))
        require(expected.isEmpty())
        if (meta(db, "server_id") != request.server || meta(db, "cursor", "0").toLong() != request.cursor) {
            return@transaction false
        }
        for (operation in request.ops) {
            db.execSQL("DELETE FROM outbox WHERE id=?", arrayOf(operation.getString("id")))
        }
        val latest = (changes + applied).groupBy(Task::id).mapValues { (_, group) -> group.maxBy(Task::revision) }
        for ((taskId, task) in latest) {
            if ((find(db, taskId)?.revision ?: 0) > task.revision) continue
            var updated = task
            db.rawQuery("SELECT at,patch FROM outbox WHERE task_id=? ORDER BY seq", arrayOf(taskId)).use {
                while (it.moveToNext()) updated = updated.patched(taskId, it.getString(0), JSONObject(it.getString(1)))
            }
            put(db, updated)
        }
        setMeta(db, "server_id", server)
        setMeta(db, "cursor", cursor.toString())
        if (!more) setMeta(db, "synced_at", now())
        true
    }

    companion object {
        @Volatile private var store: Store? = null
        fun open(context: Context): Store = store ?: synchronized(this) {
            store ?: Store(context.applicationContext).apply { setWriteAheadLoggingEnabled(true) }
                .also { store = it }
        }
    }
}

private const val MARKUP = "\\`*_{}[]<>|~"

internal fun markdown(tasks: List<Task>): String = buildString {
    for (task in tasks) {
        append(if (task.done) "- [x] " else "- [ ] ")
        for (character in task.title) {
            if (character in MARKUP) append('\\')
            append(character)
        }
        append('\n')
    }
}

private val checkbox = Regex("""^[-*+]\s+\[([ xX])]\s+(.+)$""")
internal fun importMarkdown(text: String): List<Draft> = text.lineSequence().mapNotNull { line ->
    val match = checkbox.matchEntire(line.trim()) ?: return@mapNotNull null
    val title = match.groupValues[2].trim().let { raw ->
        buildString {
            var index = 0
            while (index < raw.length) {
                if (raw[index] == '\\' && index + 1 < raw.length && raw[index + 1] in MARKUP) index++
                append(raw[index++])
            }
        }
    }
    Draft(title, match.groupValues[1] != " ")
}.toList()
