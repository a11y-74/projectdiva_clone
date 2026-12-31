package org.comfy.port

import android.Manifest
import android.content.Context
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Build
import android.os.Environment
import android.provider.DocumentsContract
import android.provider.OpenableColumns
import androidx.core.content.ContextCompat
import java.util.zip.CRC32
import java.io.File
import java.io.FileInputStream
import java.io.FileOutputStream
import java.util.TreeMap
import java.util.zip.ZipFile

data class ModSongInfo(
    val pvId: Int,
    val title: String,
    val difficulties: List<String>
)

data class ModPackInfo(
    val name: String,
    val dir: File,
    val songs: List<ModSongInfo>,
    val isAssetsMod: Boolean = false
)

object LauncherPrefs {
    private const val PREFS_NAME = "project_diva_ft_launcher"
    private const val KEY_STORAGE_ROOT = "storage_root"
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

    fun hasStoragePermission(context: Context): Boolean {
        return if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            Environment.isExternalStorageManager()
        } else {
            ContextCompat.checkSelfPermission(
                context, Manifest.permission.WRITE_EXTERNAL_STORAGE
            ) == PackageManager.PERMISSION_GRANTED
        }
    }

    fun suggestedDefaultStorageRoot(): File =
        File(Environment.getExternalStorageDirectory(), "ProjectDivaFT")

    fun getStorageRoot(context: Context): File? {
        val saved = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
            .getString(KEY_STORAGE_ROOT, null)
        return saved?.takeIf { it.isNotBlank() }?.let(::File)
    }

    fun isStorageConfigured(context: Context): Boolean {
        if (!hasStoragePermission(context)) return false
        val root = getStorageRoot(context) ?: return false
        return root.isDirectory && root.canRead() && root.canWrite()
    }

    fun setStorageRoot(context: Context, dir: File) {
        dir.mkdirs()
        val assets = File(dir, "assets").apply { mkdirs() }
        val rom = File(dir, "rom").apply { mkdirs() }
        File(rom, "mods").mkdirs()
        context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE).edit()
            .putString(KEY_STORAGE_ROOT, dir.absolutePath)
            .putString(KEY_ASSETS_DIR, assets.absolutePath)
            .putString(KEY_MODS_DIR, rom.absolutePath)
            .apply()
    }

    fun resolveTreeUriToFile(uri: Uri): File? {
        val docId = runCatching { DocumentsContract.getTreeDocumentId(uri) }.getOrNull() ?: return null
        val parts = docId.split(':', limit = 2)
        if (parts.isEmpty()) return null
        val volume = parts[0]
        val rel = parts.getOrNull(1)?.trim('/') ?: ""
        return when {
            volume.equals("primary", ignoreCase = true) -> {
                val base = Environment.getExternalStorageDirectory()
                if (rel.isEmpty()) File(base, "ProjectDivaFT") else File(base, rel)
            }
            volume.equals("home", ignoreCase = true) -> {
                val docs = Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOCUMENTS)
                if (rel.isEmpty()) File(docs, "ProjectDivaFT") else File(docs, rel)
            }
            else -> {
                val cand = File("/storage/$volume", rel)
                if (cand.parentFile?.exists() == true || cand.exists()) cand else null
            }
        }
    }

    fun legacyAppStorageRoot(context: Context): File? = context.getExternalFilesDir(null)

    private fun isCacheEntry(file: File): Boolean {
        val name = file.name.lowercase()
        return name == ".shader_cache" || name == ".tex_cache" || name == ".usm_cache"
    }

    fun hasLegacyAppStorageData(context: Context, targetRoot: File): Boolean {
        val legacy = legacyAppStorageRoot(context) ?: return false
        if (!legacy.isDirectory) return false
        val legacyCanon = runCatching { legacy.canonicalPath }.getOrDefault(legacy.absolutePath)
        val targetCanon = runCatching { targetRoot.canonicalPath }.getOrDefault(targetRoot.absolutePath)
        if (legacyCanon == targetCanon) return false
        fun containsRealFile(dir: File): Boolean {
            val kids = dir.listFiles() ?: return false
            for (k in kids) {
                if (isCacheEntry(k)) continue
                if (k.isFile && k.length() > 0L) return true
                if (k.isDirectory && containsRealFile(k)) return true
            }
            return false
        }
        return containsRealFile(legacy)
    }

    /**
     * Safely migrates all existing files from old app-private storage (Android/data/<pkg>/files)
     * into the user's chosen device storage folder (assets/, rom/, rom/mods/, saves).
     * Never deletes a source file until the destination copy is verified byte-for-byte in size.
     */
    fun migrateLegacyAppStorage(
        context: Context,
        targetRoot: File,
        onProgress: (done: Int, total: Int, currentName: String) -> Unit
    ): Int {
        val legacy = legacyAppStorageRoot(context) ?: return 0
        if (!legacy.isDirectory) return 0
        val legacyCanon = runCatching { legacy.canonicalPath }.getOrDefault(legacy.absolutePath)
        val targetCanon = runCatching { targetRoot.canonicalPath }.getOrDefault(targetRoot.absolutePath)
        if (legacyCanon == targetCanon) return 0

        targetRoot.mkdirs()
        val dstAssets = File(targetRoot, "assets").apply { mkdirs() }
        val dstRom = File(targetRoot, "rom").apply { mkdirs() }
        val dstMods = File(dstRom, "mods").apply { mkdirs() }

        val jobs = mutableListOf<Pair<File, File>>()
        fun enqueueTree(srcDir: File, dstDir: File) {
            val entries = srcDir.listFiles() ?: return
            for (entry in entries) {
                if (isCacheEntry(entry)) continue
                val dest = File(dstDir, entry.name)
                if (entry.isDirectory) enqueueTree(entry, dest)
                else if (entry.isFile) jobs.add(entry to dest)
            }
        }
        for (top in legacy.listFiles().orEmpty()) {
            if (isCacheEntry(top)) continue
            when {
                top.isDirectory && (top.name == "assets" || top.name == "assets_data") ->
                    enqueueTree(top, dstAssets)
                top.isDirectory && top.name == "rom" ->
                    enqueueTree(top, dstRom)
                top.isDirectory && top.name == "mods" ->
                    enqueueTree(top, dstMods)
                top.isDirectory ->
                    enqueueTree(top, File(targetRoot, top.name))
                top.isFile ->
                    jobs.add(top to File(targetRoot, top.name))
            }
        }
        if (jobs.isEmpty()) return 0

        val buf = ByteArray(256 * 1024)
        var migrated = 0
        val total = jobs.size
        for ((index, pair) in jobs.withIndex()) {
            val (src, dst) = pair
            onProgress(index + 1, total, src.name)
            dst.parentFile?.mkdirs()
            val expectedLen = src.length()
            if (dst.isFile && dst.length() == expectedLen && expectedLen > 0L) {
                // Already present with identical size; keep destination and remove duplicate legacy copy
                src.delete()
                migrated++
                continue
            }
            if (!dst.exists() && src.renameTo(dst)) {
                migrated++
                continue
            }
            val tmp = File(dst.parentFile, "${dst.name}.migrate.tmp")
            try {
                var copied = 0L
                FileInputStream(src).use { input ->
                    FileOutputStream(tmp).use { output ->
                        while (true) {
                            val n = input.read(buf)
                            if (n < 0) break
                            output.write(buf, 0, n)
                            copied += n
                        }
                        output.fd.sync()
                    }
                }
                check(copied == expectedLen) { "Size mismatch while migrating ${src.name}" }
                if (dst.exists()) dst.delete()
                check(tmp.renameTo(dst)) { "Failed to finalize migrated file ${src.name}" }
                if (dst.isFile && dst.length() == expectedLen) {
                    src.delete()
                }
                migrated++
            } finally {
                if (tmp.exists()) tmp.delete()
            }
        }

        // Remove leftover empty directories and obsolete cache folders from legacy storage
        fun pruneEmptyAndCaches(dir: File) {
            for (child in dir.listFiles().orEmpty()) {
                if (isCacheEntry(child)) {
                    child.deleteRecursively()
                } else if (child.isDirectory) {
                    pruneEmptyAndCaches(child)
                    if (child.listFiles().isNullOrEmpty()) child.delete()
                }
            }
        }
        pruneEmptyAndCaches(legacy)
        return migrated
    }

    /** Clears all shader & texture caches so the next launch compiles fresh shaders cleanly. */
    fun clearAllCaches(context: Context, assetsDir: File, modsDir: File) {
        val cacheTargets = mutableListOf(
            File(modsDir, ".shader_cache"),
            File(modsDir, ".tex_cache"),
            File(assetsDir, ".shader_cache"),
            File(assetsDir, ".tex_cache")
        )
        getStorageRoot(context)?.let { root ->
            cacheTargets.add(File(root, ".shader_cache"))
            cacheTargets.add(File(root, ".tex_cache"))
        }
        for (dir in cacheTargets) {
            runCatching { if (dir.exists()) dir.deleteRecursively() }
        }
        runCatching {
            context.cacheDir.listFiles().orEmpty().forEach { entry ->
                entry.deleteRecursively()
            }
        }
        runCatching {
            context.codeCacheDir.listFiles().orEmpty().forEach { it.deleteRecursively() }
        }
    }

    fun defaultAssetsDir(context: Context): File {
        val storageRoot = getStorageRoot(context)
        if (storageRoot != null && hasStoragePermission(context)) {
            return File(storageRoot, "assets").apply { mkdirs() }
        }
        val base = context.getExternalFilesDir(null) ?: context.filesDir
        val current = File(base, "assets")
        val legacy = File(base, "assets_data")
        if (!current.exists() && legacy.isDirectory && !legacy.renameTo(current)) return legacy
        if (!hasRequiredAssets(current) && hasRequiredAssets(legacy)) return legacy
        return current.apply { mkdirs() }
    }

    fun defaultModsDir(context: Context): File {
        val storageRoot = getStorageRoot(context)
        if (storageRoot != null && hasStoragePermission(context)) {
            return File(storageRoot, "rom").apply { mkdirs() }
        }
        return File(context.getExternalFilesDir(null) ?: context.filesDir, "rom").apply { mkdirs() }
    }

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
        val base = ArchiveExtractor.stripArchiveExtension(raw).trim()
        val cleaned = base.replace(Regex("[\\\\/:*?\"<>|]+"), "_").trim('.', ' ')
        return if (cleaned.isNotEmpty()) cleaned else "ModPack"
    }

    /**
     * Extracts the SEGA base assets archive (ZIP, RAR, 7z, TAR.*) directly into the game assets folder.
     * Automatically strips a single leading wrapper folder before dev_rom/.
     */
    fun extractAssetsZip(
        context: Context,
        zipUri: Uri,
        targetDir: File,
        onProgress: (Int) -> Unit
    ): Int {
        val displayName = queryDisplayName(context, zipUri)
        return withArchiveFile(context, zipUri) { file ->
            val entries = ArchiveExtractor.listEntries(file, displayName)
            val prefix = ArchiveExtractor.detectAssetsStripPrefix(entries)
            ArchiveExtractor.extract(file, targetDir, prefix, displayName, onProgress)
        }
    }

    /**
     * Extracts a mod pack archive (ZIP, RAR, 7z, TAR.*) into <modsRoot>/mods/<modName>/ so multiple
     * mod packs coexist cleanly without overwriting each other's pv_db.txt.
     */
    fun extractModZip(
        context: Context,
        zipUri: Uri,
        modsRoot: File,
        onProgress: (Int) -> Unit
    ): Pair<String, Int> {
        val displayName = queryDisplayName(context, zipUri)
        val fallbackName = sanitizeFolderName(displayName)
        val modsContainer = File(modsRoot, "mods").apply { mkdirs() }

        return withArchiveFile(context, zipUri) { file ->
            val entries = ArchiveExtractor.listEntries(file, displayName)
            val (wrapperDir, stripPrefix) = ArchiveExtractor.detectSingleWrapper(entries)
            val modName = if (wrapperDir != null) sanitizeFolderName(wrapperDir) else fallbackName
            val modTargetDir = File(modsContainer, modName)

            modName to ArchiveExtractor.extract(file, modTargetDir, stripPrefix, displayName, onProgress)
        }
    }

    private fun <T> withArchiveFile(context: Context, uri: Uri, action: (File) -> T): T {
        val file = File.createTempFile("pack-", ".archive", context.cacheDir)
        try {
            val source = context.contentResolver.openInputStream(uri) ?: error("Cannot open selected archive")
            source.use { input -> file.outputStream().use { input.copyTo(it, 256 * 1024) } }
            return action(file)
        } finally {
            file.delete()
        }
    }

    internal fun extractArchive(zip: ZipFile, targetDir: File, stripPrefix: String, onProgress: (Int) -> Unit): Int {
        targetDir.mkdirs()
        val canonicalRoot = targetDir.canonicalPath + File.separator
        var extracted = 0

        val buffer = ByteArray(128 * 1024)
        for (entry in zip.entries()) {
            var rel = entry.name.replace('\\', '/').trimStart('/')
            if (stripPrefix.isNotEmpty() && rel.startsWith(stripPrefix)) {
                rel = rel.removePrefix(stripPrefix)
            }
            if (rel.isNotEmpty() && !rel.startsWith("__MACOSX/") && !rel.endsWith(".dll", true)) {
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
                            val crc = CRC32()
                            var size = 0L
                            zip.getInputStream(entry).use { input ->
                                while (true) {
                                    val n = input.read(buffer)
                                    if (n < 0) break
                                    crc.update(buffer, 0, n)
                                    fos.write(buffer, 0, n)
                                    size += n
                                }
                            }
                            check(size == entry.size && crc.value == entry.crc) { "ZIP checksum mismatch for $rel" }
                        }
                        if (outFile.exists()) outFile.delete()
                        check(tmp.renameTo(outFile)) { "Cannot replace $rel" }
                    } catch (e: java.io.IOException) {
                        throw java.io.IOException("$rel — ${e.message}", e)
                    } finally {
                        tmp.delete()
                    }
                    extracted++
                    if (extracted % 10 == 0) onProgress(extracted)
                }
            }
        }

        onProgress(extracted)
        return extracted
    }

    /** Scans all installed mod packs and returns a structured hierarchy (mod -> songs -> difficulties). */
    fun scanInstalledMods(modsRoot: File): List<ModPackInfo> {
        val result = mutableListOf<ModPackInfo>()
        val titles = mutableMapOf<Int, String>()
        if (!modsRoot.isDirectory) return result

        // 1. Direct root pack (if user put *_pv_db.txt directly in rom/)
        val rootSongs = parsePvDbInFolder(modsRoot)
        if (rootSongs.isNotEmpty()) {
            result.add(ModPackInfo("Base Pack", modsRoot, rootSongs))
        }

        // 2. Installed mod folders under rom/mods/<ModName> (respecting order.txt priority)
        val modsDir = File(modsRoot, "mods")
        if (modsDir.isDirectory) {
            val allFolders = modsDir.listFiles().orEmpty()
                .filter { it.isDirectory }
                .sortedBy { it.name.lowercase() }
                .toMutableList()
            val orderedFolders = mutableListOf<File>()
            val orderFile = listOf(File(modsDir, "order.txt"), File(modsRoot, "order.txt"))
                .firstOrNull { it.isFile }
            if (orderFile != null) {
                runCatching {
                    orderFile.readLines().forEach { raw ->
                        val name = raw.trim()
                        if (name.isNotEmpty()) {
                            val idx = allFolders.indexOfFirst { it.name == name }
                            if (idx >= 0) orderedFolders.add(allFolders.removeAt(idx))
                        }
                    }
                }
            }
            orderedFolders.addAll(allFolders)
            orderedFolders.forEach { modFolder ->
                fun resolveDbFolder(dir: File): File {
                    val nestedRom = File(dir, "rom")
                    if (nestedRom.isDirectory) return nestedRom
                    val subDirs = dir.listFiles().orEmpty().filter {
                        it.isDirectory && it.name.lowercase() !in setOf(
                            "2d", "script", "script_nc", "sound", "movie", "objset", "auth_3d", "rob"
                        )
                    }
                    if (subDirs.size == 1) {
                        val innerRom = File(subDirs[0], "rom")
                        if (innerRom.isDirectory) return innerRom
                        if (File(subDirs[0], "nc_db.toml").isFile || File(subDirs[0], "mod_pv_db.txt").isFile)
                            return subDirs[0]
                    }
                    return dir
                }
                val dbFolder = resolveDbFolder(modFolder)
                val translation = modFolder.name.equals("rom_en_titles", true) ||
                    modFolder.name.equals("Arcade_EN_Titles_Patch", true)
                val songs = parsePvDbInFolder(dbFolder, if (translation) titles else null)
                fun hasUiOrAssetContent(dir: File): Boolean {
                    if (File(dir, "nc_db.toml").isFile ||
                        File(dir, "mod_nc_db.toml").isFile ||
                        File(dir, "config.toml").isFile ||
                        File(dir, "script_nc").isDirectory ||
                        File(dir, "2d").isDirectory ||
                        File(dir, "2d_en").isDirectory ||
                        File(dir, "sound").isDirectory ||
                        File(dir, "objset").isDirectory) return true
                    val steamVariants = listOf(
                        "rom_steam_en", "rom_steam", "rom_switch_en", "rom_switch", "rom_ps4_en", "rom_ps4"
                    )
                    return steamVariants.any { v ->
                        val vDir = File(dir, v)
                        vDir.isDirectory && (File(vDir, "rom/2d").isDirectory || File(vDir, "2d").isDirectory || File(vDir, "rom").isDirectory)
                    }
                }
                val isAssets = songs.isEmpty() && (
                    hasUiOrAssetContent(dbFolder) ||
                    hasUiOrAssetContent(modFolder) ||
                    modFolder.listFiles().orEmpty().any { it.isDirectory && hasUiOrAssetContent(it) }
                )
                result.add(ModPackInfo(modFolder.name, modFolder, songs, isAssets))
            }
        }
        return result.map { pack ->
            pack.copy(songs = pack.songs.map { song ->
                titles[song.pvId]?.let { song.copy(title = it) } ?: song
            }.sortedBy { it.title.lowercase() })
        }
    }

    fun saveModOrder(modsRoot: File, orderedNames: List<String>) {
        val modsDir = File(modsRoot, "mods").apply { mkdirs() }
        val content = orderedNames.joinToString("\n", postfix = if (orderedNames.isEmpty()) "" else "\n")
        runCatching { File(modsDir, "order.txt").writeText(content) }
        runCatching { File(modsRoot, "order.txt").writeText(content) }
    }

    private fun parsePvDbInFolder(folder: File, titles: MutableMap<Int, String>? = null): List<ModSongInfo> {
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
            props["song_name_en"]?.takeIf { it.isNotBlank() }?.let { titles?.put(id, it) }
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
        return songs
    }
}
