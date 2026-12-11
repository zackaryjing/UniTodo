# Sync protocol v1

Clients send one JSON request per batch to `POST /api/v1/sync`, authenticated with `Authorization: Bearer <token>`. An empty `server_id` and `since: 0` start a pairing. Subsequent requests identify the same server database and use the cursor of the last committed response.

```json
{
  "version": 1,
  "server_id": "",
  "since": 0,
  "operations": [{
    "id": "110efab7-d4f3-43d2-81c0-7c057aad95ae",
    "task_id": "e811e366-7526-46ee-a2ca-e2a2ff22f817",
    "at": "2026-12-11T12:00:00.000Z",
    "patch": {"title": "Review notes", "created_at": "2026-12-11T12:00:00.000Z", "position": 1024}
  }]
}
```

An operation patches only supplied fields. A new task requires `title`, `created_at` and `position`. Completion patches include `completed` and `completed_at` together. Deletion sets `deleted_at` to a timestamp, and explicitly restoring a task sets it to null. Ordinary edits preserve tombstones.

A successful response contains `version`, `server_id`, `cursor`, `more`, `changes` and `applied`. `changes` contains current task records ordered by increasing server revision since the request cursor. `applied` contains current task records for every task referenced by the submitted operations, including retries. Every record has `id`, `title`, `completed`, `note`, `tags`, `position`, `created_at`, `updated_at`, `completed_at`, `deleted_at` and `revision`. Dates use UTC with milliseconds. Nullable dates use JSON null. Positions are signed integers between –2⁵² and 2⁵².

A request may contain up to 100 operations. A response contains up to 100 changes and 100 applied tasks. A client sends another request when `more` is true or changes remain queued. In a SQLite transaction the server records each new operation UUID, assigns a revision and updates its task. The client atomically acknowledges sent operations, reconciles task records with any remaining local operations and advances its cursor. If a concurrent sync has already moved the cursor, the client retries with the current cursor. The last server-accepted write to a field wins. Timestamps serve display and history, and server revisions control synchronization.

HTTP 401 indicates an invalid token. HTTP 409 indicates a mismatched server identifier or invalidated cursor, such as after restoring an older server backup. Pair a fresh client database or restore the matching server copy in that case.
