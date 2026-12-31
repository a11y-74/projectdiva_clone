package org.comfy.port

import android.database.Cursor
import android.database.MatrixCursor
import android.os.CancellationSignal
import android.os.ParcelFileDescriptor
import android.provider.DocumentsContract
import android.provider.DocumentsProvider
import java.io.File

/** Separate "Game files" location in Android's Files / DocumentsUI picker. */
class GameFilesProvider : DocumentsProvider() {
    private val root: File
        get() {
            val ctx = requireNotNull(context)
            val chosen = LauncherPrefs.getStorageRoot(ctx)?.takeIf { it.isDirectory && it.canRead() }
            return (chosen ?: requireNotNull(ctx.getExternalFilesDir(null))).canonicalFile.also { it.mkdirs() }
        }

    private fun file(id: String): File {
        val base = root
        val resolved = if (id == "root") base else File(base, id.removePrefix("root/")).canonicalFile
        require(resolved == base || resolved.path.startsWith(base.path + File.separator))
        return resolved
    }

    private fun id(file: File): String =
        if (file.canonicalFile == root) "root" else
            "root/" + file.canonicalFile.relativeTo(root).invariantSeparatorsPath

    private fun mime(file: File): String = if (file.isDirectory)
        DocumentsContract.Document.MIME_TYPE_DIR else
        when (file.extension.lowercase()) {
            "ogg" -> "audio/ogg"
            "wav" -> "audio/wav"
            "mp4" -> "video/mp4"
            "webm" -> "video/webm"
            "png" -> "image/png"
            "jpg", "jpeg" -> "image/jpeg"
            "txt" -> "text/plain"
            else -> "application/octet-stream"
        }

    private val rootColumns = arrayOf(
        DocumentsContract.Root.COLUMN_ROOT_ID, DocumentsContract.Root.COLUMN_DOCUMENT_ID,
        DocumentsContract.Root.COLUMN_TITLE, DocumentsContract.Root.COLUMN_FLAGS,
        DocumentsContract.Root.COLUMN_MIME_TYPES, DocumentsContract.Root.COLUMN_AVAILABLE_BYTES)
    private val docColumns = arrayOf(
        DocumentsContract.Document.COLUMN_DOCUMENT_ID, DocumentsContract.Document.COLUMN_DISPLAY_NAME,
        DocumentsContract.Document.COLUMN_MIME_TYPE, DocumentsContract.Document.COLUMN_SIZE,
        DocumentsContract.Document.COLUMN_LAST_MODIFIED, DocumentsContract.Document.COLUMN_FLAGS)

    override fun onCreate() = true

    override fun queryRoots(projection: Array<out String>?): Cursor =
        MatrixCursor(projection ?: rootColumns).apply {
            val row = newRow()
            for (column in columnNames) row.add(column, when (column) {
                DocumentsContract.Root.COLUMN_ROOT_ID, DocumentsContract.Root.COLUMN_DOCUMENT_ID -> "root"
                DocumentsContract.Root.COLUMN_TITLE -> context?.getString(R.string.files_root)
                DocumentsContract.Root.COLUMN_FLAGS ->
                    DocumentsContract.Root.FLAG_SUPPORTS_CREATE or DocumentsContract.Root.FLAG_LOCAL_ONLY
                DocumentsContract.Root.COLUMN_MIME_TYPES -> "*/*"
                DocumentsContract.Root.COLUMN_AVAILABLE_BYTES -> root.freeSpace
                else -> null
            })
        }

    private fun append(cursor: MatrixCursor, entry: File) {
        val row = cursor.newRow()
        for (column in cursor.columnNames) row.add(column, when (column) {
            DocumentsContract.Document.COLUMN_DOCUMENT_ID -> id(entry)
            DocumentsContract.Document.COLUMN_DISPLAY_NAME ->
                if (entry == root) context?.getString(R.string.files_root) else entry.name
            DocumentsContract.Document.COLUMN_MIME_TYPE -> mime(entry)
            DocumentsContract.Document.COLUMN_SIZE -> if (entry.isFile) entry.length() else 0L
            DocumentsContract.Document.COLUMN_LAST_MODIFIED -> entry.lastModified()
            DocumentsContract.Document.COLUMN_FLAGS -> if (entry.isDirectory)
                DocumentsContract.Document.FLAG_DIR_SUPPORTS_CREATE else
                DocumentsContract.Document.FLAG_SUPPORTS_WRITE or DocumentsContract.Document.FLAG_SUPPORTS_DELETE
            else -> null
        })
    }

    override fun queryDocument(documentId: String, projection: Array<out String>?): Cursor =
        MatrixCursor(projection ?: docColumns).apply { append(this, file(documentId)) }

    override fun queryChildDocuments(
        parentDocumentId: String, projection: Array<out String>?, sortOrder: String?
    ): Cursor = MatrixCursor(projection ?: docColumns).apply {
        for (child in file(parentDocumentId).listFiles().orEmpty().sortedBy { it.name.lowercase() })
            append(this, child)
    }

    override fun openDocument(
        documentId: String, mode: String, signal: CancellationSignal?
    ): ParcelFileDescriptor = ParcelFileDescriptor.open(
        file(documentId), ParcelFileDescriptor.parseMode(mode))

    override fun createDocument(parentDocumentId: String, mimeType: String, displayName: String): String {
        require(displayName.isNotBlank() && displayName != "." && displayName != ".." &&
            '/' !in displayName && '\\' !in displayName)
        val parent = file(parentDocumentId)
        require(parent.isDirectory)
        val target = File(parent, displayName)
        require(!target.exists())
        check(if (mimeType == DocumentsContract.Document.MIME_TYPE_DIR)
            target.mkdir() else target.createNewFile())
        return id(target)
    }

    override fun deleteDocument(documentId: String) {
        val target = file(documentId)
        require(target != root && target.delete()) // Never recursively delete a song pack.
    }
}
