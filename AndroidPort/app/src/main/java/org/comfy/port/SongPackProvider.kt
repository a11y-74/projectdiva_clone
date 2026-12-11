package org.comfy.port

import android.content.ContentProvider
import android.content.ContentValues
import android.database.Cursor
import android.database.MatrixCursor
import android.net.Uri
import android.os.Binder
import android.os.Bundle
import android.os.ParcelFileDescriptor
import android.provider.OpenableColumns
import java.io.File
import java.io.FileNotFoundException

/** Read-only bridge to the existing song pack for the separately installed test APK. */
class SongPackProvider : ContentProvider() {
    companion object {
        const val AUTHORITY = "org.comfy.port.songs"

        fun uri(relative: String): Uri =
            Uri.Builder().scheme("content").authority(AUTHORITY).appendPath("rom")
                .apply { relative.split('/').forEach(::appendPath) }.build()
    }

    override fun onCreate() = true

    private fun requireTrustedCaller() {
        val ctx = context ?: throw SecurityException("No context")
        val uid = Binder.getCallingUid()
        if (uid == android.os.Process.myUid()) return
        val names = ctx.packageManager.getPackagesForUid(uid).orEmpty()
        if ("org.comfy.port.latency512" !in names ||
            ctx.packageManager.checkSignatures(uid, android.os.Process.myUid()) !=
            android.content.pm.PackageManager.SIGNATURE_MATCH)
            throw SecurityException("Only the signed comparison APK may read songs")
    }

    private fun resolve(relative: String): File {
        val base = File(context?.getExternalFilesDir(null), "rom").canonicalFile
        val file = File(base, relative).canonicalFile
        if (file != base && !file.path.startsWith(base.path + File.separator))
            throw FileNotFoundException("Path outside song pack")
        return file
    }

    override fun call(method: String, arg: String?, extras: Bundle?): Bundle? {
        requireTrustedCaller()
        if (method != "list") return super.call(method, arg, extras)
        val folder = resolve(arg.orEmpty())
        val names = folder.listFiles()?.map { it.name }?.sorted()
            ?: throw FileNotFoundException("Not a song-pack directory")
        return Bundle().apply { putStringArrayList("names", ArrayList(names)) }
    }

    override fun openFile(uri: Uri, mode: String): ParcelFileDescriptor {
        requireTrustedCaller()
        if (mode != "r" || uri.pathSegments.firstOrNull() != "rom" ||
            uri.pathSegments.size < 2)
            throw FileNotFoundException("Read-only song file required")
        val file = resolve(uri.pathSegments.drop(1).joinToString("/"))
        if (!file.isFile) throw FileNotFoundException(file.name)
        return ParcelFileDescriptor.open(file, ParcelFileDescriptor.MODE_READ_ONLY)
    }

    override fun query(uri: Uri, projection: Array<out String>?, selection: String?,
                       selectionArgs: Array<out String>?, sortOrder: String?): Cursor {
        requireTrustedCaller()
        val file = resolve(uri.pathSegments.drop(1).joinToString("/"))
        if (!file.isFile) throw FileNotFoundException(file.name)
        val columns = projection ?: arrayOf(OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE)
        return MatrixCursor(columns).apply {
            addRow(columns.map {
                when (it) {
                    OpenableColumns.DISPLAY_NAME -> file.name
                    OpenableColumns.SIZE -> file.length()
                    else -> null
                }
            })
        }
    }

    override fun getType(uri: Uri): String? = when (uri.lastPathSegment?.substringAfterLast('.')) {
        "ogg" -> "audio/ogg"
        "mp4" -> "video/mp4"
        else -> "application/octet-stream"
    }

    override fun insert(uri: Uri, values: ContentValues?): Uri? =
        throw UnsupportedOperationException("Read-only song pack")
    override fun delete(uri: Uri, selection: String?, selectionArgs: Array<out String>?): Int =
        throw UnsupportedOperationException("Read-only song pack")
    override fun update(uri: Uri, values: ContentValues?, selection: String?,
                        selectionArgs: Array<out String>?): Int =
        throw UnsupportedOperationException("Read-only song pack")
}
