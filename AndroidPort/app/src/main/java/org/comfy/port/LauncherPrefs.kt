package org.comfy.port

import android.content.Context
import android.net.Uri
import android.os.Environment
import android.provider.DocumentsContract
import androidx.documentfile.provider.DocumentFile
import java.io.BufferedInputStream
import java.io.File
import java.io.FileOutputStream
import java.util.zip.ZipInputStream

object LauncherPrefs {
    private const val PREFS_NAME = "project_diva_ft_launcher"
    private const val KEY_ASSETS_DIR = "assets_dir"
    private const val KEY_MODS_DIR = "mods_dir"

    val REQUIRED_ASSETS = listOf(
        "dev_rom/2d/aet_gam_cmn.bin",
        "dev_rom/2d/aet_ps4_game.bin",
        "dev_rom/2d/spr_gam_cmn.farc",
        "dev_rom/2d/spr_ps4_game.farc",
        "dev_rom/2d/spr_fnt_36.farc",
        "dev_rom/fontmap.farc",
        "dev_rom/gm_btn_se_tbl.farc",
        "dev_rom/sound/button.farc"
    )

    fun defaultAssetsDir(context: Context): File =
        File(context.getExternalFilesDir(null) ?: context.filesDir, "assets_data").apply { mkdirs() }

    fun defaultModsDir(context: Context): File =
        File(context.getExternalFilesDir(null) ?: context.filesDir, "rom").apply { mkdirs() }

    fun getAssetsDir(context: Context): File {
        val saved = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
            .getString(KEY_ASSETS_DIR, null)
        if (!saved.isNullOrBlank()) {
            val f = File(saved)
            if (f.isDirectory && f.canRead()) return f
        }
        return defaultAssetsDir(context)
    }

    fun setAssetsDir(context: Context, dir: File) {
        context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
            .edit().putString(KEY_ASSETS_DIR, dir.absolutePath).apply()
    }

    fun getModsDir(context: Context): File {
        val saved = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
            .getString(KEY_MODS_DIR, null)
        if (!saved.isNullOrBlank()) {
            val f = File(saved)
            if (f.isDirectory && f.canRead()) return f
        }
        return defaultModsDir(context)
    }

    fun setModsDir(context: Context, dir: File) {
        context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
            .edit().putString(KEY_MODS_DIR, dir.absolutePath).apply()
    }

    fun missingRequiredAssets(assetsDir: File): List<String> =
        REQUIRED_ASSETS.filter { rel -> !File(assetsDir, rel).let { it.isFile && it.length() > 0L } }

    fun hasRequiredAssets(assetsDir: File): Boolean = missingRequiredAssets(assetsDir).isEmpty()

    fun countModPacksOrCharts(modsDir: File): Int {
        if (!modsDir.isDirectory) return 0
        var count = 0
        modsDir.walkTopDown().maxDepth(5).forEach { file ->
            if (!file.isFile) return@forEach
            val n = file.name.lowercase()
            if (n.endsWith("pv_db.txt") || n.endsWith(".dsc")) count++
        }
        return count
    }

    /** Best-effort resolution of a SAF tree URI to a direct readable POSIX directory. */
    fun tryResolveDirectDirectory(treeUri: Uri): File? {
        return try {
            val docId = DocumentsContract.getTreeDocumentId(treeUri)
            val split = docId.split(":", limit = 2)
            if (split.size == 2 && split[0].equals("primary", ignoreCase = true)) {
                val candidate = File(Environment.getExternalStorageDirectory(), split[1])
                if (candidate.isDirectory && candidate.canRead() && candidate.listFiles() != null) {
                    candidate
                } else null
            } else null
        } catch (_: Exception) {
            null
        }
    }

    /**
     * Extracts a ZIP archive into [targetDir] with Zip-Slip protection.
     * Automatically strips a single leading wrapper folder if present (e.g. MyAssets/dev_rom/...).
     */
    fun extractZip(
        context: Context,
        zipUri: Uri,
        targetDir: File,
        onProgress: (Int) -> Unit
    ): Int {
        targetDir.mkdirs()
        val canonicalRoot = targetDir.canonicalPath + File.separator
        var extracted = 0
        val buffer = ByteArray(64 * 1024)

        // First pass: detect if all entries live under a single wrapper directory before dev_rom/
        var stripPrefix = ""
        context.contentResolver.openInputStream(zipUri)?.use { raw ->
            ZipInputStream(BufferedInputStream(raw)).use { zis ->
                var entry = zis.nextEntry
                while (entry != null) {
                    val norm = entry.name.replace('\\', '/').trimStart('/')
                    val idx = norm.indexOf("/dev_rom/")
                    if (idx > 0 && norm.indexOf('/') == idx) {
                        stripPrefix = norm.substring(0, idx + 1)
                        break
                    }
                    entry = zis.nextEntry
                }
            }
        }

        context.contentResolver.openInputStream(zipUri)?.use { raw ->
            ZipInputStream(BufferedInputStream(raw)).use { zis ->
                var entry = zis.nextEntry
                while (entry != null) {
                    var rel = entry.name.replace('\\', '/').trimStart('/')
                    if (stripPrefix.isNotEmpty() && rel.startsWith(stripPrefix)) {
                        rel = rel.removePrefix(stripPrefix)
                    }
                    if (rel.isNotEmpty() && !rel.startsWith("__MACOSX/")) {
                        val outFile = File(targetDir, rel)
                        val canon = outFile.canonicalPath
                        if (!canon.startsWith(canonicalRoot) && canon != targetDir.canonicalPath) {
                            throw SecurityException("Blocked unsafe ZIP entry: $rel")
                        }
                        if (entry.isDirectory) {
                            outFile.mkdirs()
                        } else {
                            outFile.parentFile?.mkdirs()
                            FileOutputStream(outFile).use { fos ->
                                var n: Int
                                while (zis.read(buffer).also { n = it } > 0) {
                                    fos.write(buffer, 0, n)
                                }
                            }
                            extracted++
                            if (extracted % 10 == 0) onProgress(extracted)
                        }
                    }
                    zis.closeEntry()
                    entry = zis.nextEntry
                }
            }
        } ?: error("Cannot open selected archive")

        onProgress(extracted)
        return extracted
    }

    /** Copies a SAF DocumentTree folder into [targetDir] so native C++ has fast direct I/O. */
    fun copyDocumentTree(
        context: Context,
        treeUri: Uri,
        targetDir: File,
        preserveRootIfNamedDevRom: Boolean,
        onProgress: (Int) -> Unit
    ): Int {
        val rootDoc = DocumentFile.fromTreeUri(context, treeUri)
            ?: error("Cannot access selected folder")
        val destBase = if (preserveRootIfNamedDevRom &&
            rootDoc.name.equals("dev_rom", ignoreCase = true)) {
            File(targetDir, "dev_rom")
        } else {
            targetDir
        }
        destBase.mkdirs()

        val buffer = ByteArray(64 * 1024)
        var copied = 0

        fun copyNode(node: DocumentFile, dstDir: File) {
            for (child in node.listFiles()) {
                val name = child.name ?: continue
                if (name == "." || name == ".." || '/' in name || '\\' in name) continue
                val dst = File(dstDir, name)
                if (child.isDirectory) {
                    dst.mkdirs()
                    copyNode(child, dst)
                } else if (child.isFile) {
                    dst.parentFile?.mkdirs()
                    context.contentResolver.openInputStream(child.uri)?.use { input ->
                        FileOutputStream(dst).use { output ->
                            var n: Int
                            while (input.read(buffer).also { n = it } > 0) {
                                output.write(buffer, 0, n)
                            }
                        }
                    }
                    copied++
                    if (copied % 10 == 0) onProgress(copied)
                }
            }
        }

        copyNode(rootDoc, destBase)
        onProgress(copied)
        return copied
    }
}
