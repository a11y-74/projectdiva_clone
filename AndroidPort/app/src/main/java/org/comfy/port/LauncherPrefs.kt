package org.comfy.port

import android.content.Context
import android.net.Uri
import android.provider.OpenableColumns
import java.io.BufferedInputStream
import java.io.File
import java.io.FileOutputStream
import java.util.TreeMap
import java.util.zip.ZipInputStream

data class ModSongInfo(
    val pvId: Int,
    val title: String,
    val difficulties: List<String>
)

data class ModPackInfo(
    val name: String,
    val dir: File,
    val songs: List<ModSongInfo>
)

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

    fun defaultAssetsDir(context: Context): File {
        val base = context.getExternalFilesDir(null) ?: context.filesDir
        val current = File(base, "assets")
        val legacy = File(base, "assets_data")
        if (!current.exists() && legacy.isDirectory && !legacy.renameTo(current)) return legacy
        if (!hasRequiredAssets(current) && hasRequiredAssets(legacy)) return legacy
        return current.apply { mkdirs() }
    }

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

    fun queryDisplayName(context: Context, uri: Uri): String {
        context.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)
            ?.use { c ->
                if (c.moveToFirst()) {
                    val name = c.getString(0)
                    if (!name.isNullOrBlank()) return name
                }
            }
        return uri.lastPathSegment?.substringAfterLast('/') ?: "mod_pack.zip"
    }

    private fun sanitizeFolderName(raw: String): String {
        val base = raw.removeSuffix(".zip").removeSuffix(".ZIP").trim()
        val cleaned = base.replace(Regex("[\\\\/:*?\"<>|]+"), "_").trim('.', ' ')
        return if (cleaned.isNotEmpty()) cleaned else "ModPack"
    }

    /**
     * Extracts the SEGA base assets ZIP directly into the app's game assets folder.
     * Automatically strips a single leading wrapper folder before dev_rom/.
     */
    fun extractAssetsZip(
        context: Context,
        zipUri: Uri,
        targetDir: File,
        onProgress: (Int) -> Unit
    ): Int {
        var stripPrefix = ""
        context.contentResolver.openInputStream(zipUri)?.use { raw ->
            ZipInputStream(BufferedInputStream(raw)).use { zis ->
                var entry = zis.nextEntry
                while (entry != null) {
                    val norm = entry.name.replace('\\', '/').trimStart('/')
                    if (norm.startsWith("dev_rom/") || norm.startsWith("rom/") ||
                        norm.startsWith("MEGA/")) break
                    val idx = norm.indexOf("/dev_rom/")
                    if (idx > 0) {
                        stripPrefix = norm.substring(0, idx + 1)
                        break
                    }
                    entry = zis.nextEntry
                }
            }
        }
        return extractZipWithPrefix(context, zipUri, targetDir, stripPrefix, onProgress)
    }

    /**
     * Extracts a mod pack ZIP into <modsRoot>/mods/<modName>/ so multiple mod packs
     * coexist cleanly without overwriting each other's pv_db.txt.
     */
    fun extractModZip(
        context: Context,
        zipUri: Uri,
        modsRoot: File,
        onProgress: (Int) -> Unit
    ): Pair<String, Int> {
        val displayName = queryDisplayName(context, zipUri)
        val modName = sanitizeFolderName(displayName)
        val modsContainer = File(modsRoot, "mods").apply { mkdirs() }
        val modTargetDir = File(modsContainer, modName)

        // Inspect top-level segments: if every file lives inside one wrapper folder (and it isn't "rom"),
        // strip that wrapper folder so modTargetDir contains rom/ or *_pv_db.txt directly.
        val topDirs = mutableSetOf<String>()
        var hasRootFile = false
        context.contentResolver.openInputStream(zipUri)?.use { raw ->
            ZipInputStream(BufferedInputStream(raw)).use { zis ->
                var entry = zis.nextEntry
                while (entry != null) {
                    val norm = entry.name.replace('\\', '/').trimStart('/')
                    if (norm.isNotEmpty() && !norm.startsWith("__MACOSX/")) {
                        val slash = norm.indexOf('/')
                        if (slash < 0) {
                            if (!entry.isDirectory) hasRootFile = true
                        } else {
                            topDirs.add(norm.substring(0, slash))
                        }
                    }
                    entry = zis.nextEntry
                }
            }
        }
        val stripPrefix = if (!hasRootFile && topDirs.size == 1 && !topDirs.first().equals("rom", true)) {
            topDirs.first() + "/"
        } else {
            ""
        }

        val count = extractZipWithPrefix(context, zipUri, modTargetDir, stripPrefix, onProgress)
        return modName to count
    }

    private fun extractZipWithPrefix(
        context: Context,
        zipUri: Uri,
        targetDir: File,
        stripPrefix: String,
        onProgress: (Int) -> Unit
    ): Int {
        targetDir.mkdirs()
        val canonicalRoot = targetDir.canonicalPath + File.separator
        var extracted = 0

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
                            // Replace only after the complete entry (including CRC) has been read.
                            val tmp = File.createTempFile("import-", ".tmp", outFile.parentFile)
                            try {
                                FileOutputStream(tmp).use { fos ->
                                    zis.copyTo(fos, 64 * 1024)
                                }
                                check(tmp.renameTo(outFile)) { "Cannot replace $rel" }
                            } finally {
                                tmp.delete()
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

    /** Scans all installed mod packs and returns a structured hierarchy (mod -> songs -> difficulties). */
    fun scanInstalledMods(modsRoot: File): List<ModPackInfo> {
        val result = mutableListOf<ModPackInfo>()
        if (!modsRoot.isDirectory) return result

        // 1. Direct root pack (if user put *_pv_db.txt directly in rom/)
        val rootSongs = parsePvDbInFolder(modsRoot)
        if (rootSongs.isNotEmpty()) {
            result.add(ModPackInfo("Base Pack", modsRoot, rootSongs))
        }

        // 2. Installed mod folders under rom/mods/<ModName>
        val modsDir = File(modsRoot, "mods")
        if (modsDir.isDirectory) {
            modsDir.listFiles().orEmpty()
                .filter { it.isDirectory }
                .sortedBy { it.name.lowercase() }
                .forEach { modFolder ->
                    val nestedRom = File(modFolder, "rom")
                    val dbFolder = if (nestedRom.isDirectory) nestedRom else modFolder
                    val songs = parsePvDbInFolder(dbFolder)
                    result.add(ModPackInfo(modFolder.name, modFolder, songs))
                }
        }
        return result
    }

    private fun parsePvDbInFolder(folder: File): List<ModSongInfo> {
        val dbFiles = folder.listFiles().orEmpty()
            .filter { f ->
                if (!f.isFile) return@filter false
                val low = f.name.lowercase()
                if (low.endsWith(".bak") || low.endsWith(".tmp") || low.endsWith(".orig") || low.endsWith(".disabled"))
                    return@filter false
                low == "pv_db.txt" || low == "pv_db" || low.contains("_pv_db") ||
                    (low.startsWith("pv_db_") && low.endsWith(".txt"))
            }
            .sortedBy { it.name.lowercase() }
        if (dbFiles.isEmpty()) return emptyList()

        val records = TreeMap<Int, MutableMap<String, String>>()
        for (db in dbFiles) {
            try {
                db.bufferedReader(Charsets.UTF_8).useLines { lines ->
                    lines.forEach { rawLine ->
                        val line = rawLine.removePrefix("\uFEFF").trim()
                        if (line.isEmpty() || line.startsWith("#") || !line.startsWith("pv_")) return@forEach
                        val eq = line.indexOf('=')
                        val dot = line.indexOf('.')
                        if (eq <= 0 || dot <= 3 || dot > eq) return@forEach
                        val id = line.substring(3, dot).toIntOrNull()?.takeIf { it >= 0 } ?: return@forEach
                        val key = line.substring(dot + 1, eq).trim()
                        val value = line.substring(eq + 1).trim()
                        records.getOrPut(id) { HashMap() }[key] = value
                    }
                }
            } catch (_: Exception) {}
        }

        fun formatLevel(raw: String?): String {
            if (raw.isNullOrBlank()) return ""
            val m = Regex("PV_LV_(\\d+)_(\\d+)").matchEntire(raw) ?: return ""
            val whole = m.groupValues[1].toIntOrNull() ?: return ""
            val half = m.groupValues[2].toIntOrNull() ?: 0
            return if (half == 5) " $whole.5★" else " $whole★"
        }

        val songs = mutableListOf<ModSongInfo>()
        for ((id, props) in records) {
            val title = props["song_name_en"]?.takeIf { it.isNotBlank() }
                ?: props["song_name"]?.takeIf { it.isNotBlank() }
                ?: "PV %03d".format(id)

            val diffs = mutableListOf<String>()
            val checks = listOf(
                Triple("difficulty.easy.0.", "Easy", "difficulty.easy.length"),
                Triple("difficulty.normal.0.", "Normal", "difficulty.normal.length"),
                Triple("difficulty.hard.0.", "Hard", "difficulty.hard.length"),
                Triple("difficulty.extreme.0.", "Extreme", "difficulty.extreme.length"),
                Triple("difficulty.extreme.1.", "ExExtreme", "difficulty.extreme.length")
            )
            for ((prefix, label, lenKey) in checks) {
                val script = props[prefix + "script_file_name"]
                if (!script.isNullOrBlank()) {
                    if (label == "ExExtreme" && (props[lenKey]?.toIntOrNull() ?: 0) < 2) continue
                    val lv = formatLevel(props[prefix + "level"])
                    diffs.add("$label$lv")
                }
            }
            if (diffs.isNotEmpty() || !props["song_file_name"].isNullOrBlank()) {
                songs.add(ModSongInfo(id, title, diffs))
            }
        }
        return songs.sortedBy { it.title.lowercase() }
    }
}
