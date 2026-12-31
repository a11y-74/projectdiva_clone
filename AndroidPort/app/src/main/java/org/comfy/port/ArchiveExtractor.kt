package org.comfy.port

import org.apache.commons.compress.archivers.sevenz.SevenZFile
import org.apache.commons.compress.archivers.tar.TarArchiveInputStream
import org.apache.commons.compress.archivers.zip.ZipArchiveEntry
import org.apache.commons.compress.archivers.zip.ZipArchiveInputStream
import org.apache.commons.compress.archivers.zip.ZipFile as CommonsZipFile
import org.apache.commons.compress.compressors.bzip2.BZip2CompressorInputStream
import org.apache.commons.compress.compressors.gzip.GzipCompressorInputStream
import org.apache.commons.compress.compressors.xz.XZCompressorInputStream
import org.apache.commons.compress.compressors.zstandard.ZstdCompressorInputStream
import java.io.BufferedInputStream
import java.io.File
import java.io.FileInputStream
import java.io.FileOutputStream
import java.io.IOException
import java.io.InputStream
import java.util.zip.CRC32

/**
 * Unified multi-format archive extractor for Android.
 *
 * Replaces Android's bug-prone `java.util.zip.ZipFile` (which frequently throws
 * `ZipException: invalid stored block length` on ZIP64, Deflate64, BZip2, LZMA, Zstd,
 * and mismatched local/central extra-field lengths) with Apache Commons Compress +
 * sequential `ZipArchiveInputStream` recovery fallback, and adds full support for
 * `.rar` (RAR1-RAR4 & RAR5 via native UnRAR), `.7z`, `.tar`, `.tar.gz`/`.tgz`,
 * `.tar.bz2`/`.tbz2`, `.tar.xz`/`.txz`, and `.tar.zst`/`.tzst`.
 */
object ArchiveExtractor {

    enum class Format(val label: String) {
        ZIP("ZIP"),
        RAR("RAR"),
        SEVEN_Z("7Z"),
        TAR("TAR"),
        TAR_GZ("TAR.GZ"),
        TAR_BZ2("TAR.BZ2"),
        TAR_XZ("TAR.XZ"),
        TAR_ZST("TAR.ZST"),
        UNKNOWN("UNKNOWN")
    }

    private val SUPPORTED_EXTENSIONS = listOf(
        ".tar.gz", ".tar.bz2", ".tar.xz", ".tar.zst",
        ".tgz", ".tbz2", ".txz", ".tzst",
        ".zip", ".rar", ".7z", ".tar", ".cbz", ".cbr"
    )

    private val RESERVED_ROM_TOP_DIRS = setOf(
        "rom", "rom_steam", "rom_steam_en", "rom_steam_cn", "rom_steam_fr",
        "rom_steam_ge", "rom_steam_it", "rom_steam_kr", "rom_steam_sp", "rom_steam_tw",
        "rom_switch", "rom_switch_en", "rom_ps4", "rom_ps4_en",
        "2d", "2d_en", "sound", "objset", "script", "script_nc", "movie"
    )

    fun isSupportedArchiveName(fileName: String): Boolean {
        val low = fileName.trim().lowercase()
        return SUPPORTED_EXTENSIONS.any { low.endsWith(it) }
    }

    fun stripArchiveExtension(rawName: String): String {
        val trimmed = rawName.trim()
        val low = trimmed.lowercase()
        for (ext in SUPPORTED_EXTENSIONS) {
            if (low.endsWith(ext) && trimmed.length > ext.length) {
                return trimmed.substring(0, trimmed.length - ext.length)
            }
        }
        return trimmed
    }

    fun formatTagFromName(fileName: String): String {
        val low = fileName.trim().lowercase()
        return when {
            low.endsWith(".zip") || low.endsWith(".cbz") -> "ZIP"
            low.endsWith(".rar") || low.endsWith(".cbr") -> "RAR"
            low.endsWith(".7z") -> "7Z"
            low.endsWith(".tar.gz") || low.endsWith(".tgz") -> "TAR.GZ"
            low.endsWith(".tar.xz") || low.endsWith(".txz") -> "TAR.XZ"
            low.endsWith(".tar.bz2") || low.endsWith(".tbz2") -> "TAR.BZ2"
            low.endsWith(".tar.zst") || low.endsWith(".tzst") -> "TAR.ZST"
            low.endsWith(".tar") -> "TAR"
            else -> fileName.substringAfterLast('.', "?").uppercase()
        }
    }

    fun detectFormat(file: File, fileNameHint: String = file.name): Format {
        val head = ByteArray(512)
        val n = FileInputStream(file).use { it.read(head) }
        if (n >= 4) {
            val b0 = head[0].toInt() and 0xFF
            val b1 = head[1].toInt() and 0xFF
            val b2 = head[2].toInt() and 0xFF
            val b3 = head[3].toInt() and 0xFF

            // ZIP: PK\x03\x04, PK\x05\x06, PK\x07\x08
            if (b0 == 0x50 && b1 == 0x4B && (
                    (b2 == 0x03 && b3 == 0x04) ||
                    (b2 == 0x05 && b3 == 0x06) ||
                    (b2 == 0x07 && b3 == 0x08))
            ) {
                return Format.ZIP
            }
            // RAR4: Rar!\x1A\x07\x00  |  RAR5: Rar!\x1A\x07\x01\x00
            if (n >= 7 && b0 == 0x52 && b1 == 0x61 && b2 == 0x72 && b3 == 0x21 &&
                (head[4].toInt() and 0xFF) == 0x1A && (head[5].toInt() and 0xFF) == 0x07
            ) {
                return Format.RAR
            }
            // 7z: 37 7A BC AF 27 1C
            if (n >= 6 && b0 == 0x37 && b1 == 0x7A && b2 == 0xBC && b3 == 0xAF &&
                (head[4].toInt() and 0xFF) == 0x27 && (head[5].toInt() and 0xFF) == 0x1C
            ) {
                return Format.SEVEN_Z
            }
            // GZIP: 1F 8B
            if (b0 == 0x1F && b1 == 0x8B) {
                return Format.TAR_GZ
            }
            // BZIP2: BZh
            if (b0 == 0x42 && b1 == 0x5A && b2 == 0x68) {
                return Format.TAR_BZ2
            }
            // XZ: FD 37 7A 58 5A 00
            if (n >= 6 && b0 == 0xFD && b1 == 0x37 && b2 == 0x7A && b3 == 0x58 &&
                (head[4].toInt() and 0xFF) == 0x5A && (head[5].toInt() and 0xFF) == 0x00
            ) {
                return Format.TAR_XZ
            }
            // ZSTD: 28 B5 2F FD
            if (b0 == 0x28 && b1 == 0xB5 && b2 == 0x2F && b3 == 0xFD) {
                return Format.TAR_ZST
            }
            // TAR: "ustar" at offset 257
            if (n >= 262 &&
                head[257] == 'u'.code.toByte() && head[258] == 's'.code.toByte() &&
                head[259] == 't'.code.toByte() && head[260] == 'a'.code.toByte() &&
                head[261] == 'r'.code.toByte()
            ) {
                return Format.TAR
            }
            // Detect HTML/XML error responses downloaded instead of an archive
            val ascii = String(head, 0, n.coerceAtMost(128), Charsets.ISO_8859_1).trimStart().lowercase()
            if (ascii.startsWith("<!doctype") || ascii.startsWith("<html") || ascii.startsWith("<?xml")) {
                throw IOException("File is not a valid archive (HTML/error page)")
            }
        }

        val low = fileNameHint.trim().lowercase()
        return when {
            low.endsWith(".zip") || low.endsWith(".cbz") -> Format.ZIP
            low.endsWith(".rar") || low.endsWith(".cbr") -> Format.RAR
            low.endsWith(".7z") -> Format.SEVEN_Z
            low.endsWith(".tar.gz") || low.endsWith(".tgz") -> Format.TAR_GZ
            low.endsWith(".tar.bz2") || low.endsWith(".tbz2") -> Format.TAR_BZ2
            low.endsWith(".tar.xz") || low.endsWith(".txz") -> Format.TAR_XZ
            low.endsWith(".tar.zst") || low.endsWith(".tzst") -> Format.TAR_ZST
            low.endsWith(".tar") -> Format.TAR
            else -> Format.UNKNOWN
        }
    }

    fun detectAssetsStripPrefix(entries: List<String>): String {
        val roots = listOf("dev_rom/", "rom/", "MEGA/")
        return entries.asSequence()
            .map { it.replace('\\', '/').trimStart('/') }
            .mapNotNull { name ->
                if (roots.any { name.startsWith(it) }) ""
                else roots.map { name.indexOf("/$it") }.filter { it >= 0 }.minOrNull()
                    ?.let { name.substring(0, it + 1) }
            }
            .minByOrNull { it.length }
            .orEmpty()
    }

    /**
     * Returns (cleanWrapperNameOrNull, stripPrefix). If every non-junk entry lives inside
     * a single non-reserved top-level folder, returns that folder name and "<folder>/".
     */
    fun detectSingleWrapper(entries: List<String>): Pair<String?, String> {
        val topDirs = mutableSetOf<String>()
        var hasRootFile = false
        for (raw in entries) {
            val norm = raw.replace('\\', '/').trimStart('/')
            if (norm.isEmpty() || norm.startsWith("__MACOSX/") || norm.equals(".DS_Store", true)) continue
            val isDir = norm.endsWith("/")
            val trimmed = norm.trimEnd('/')
            val slash = trimmed.indexOf('/')
            if (slash < 0) {
                if (!isDir) hasRootFile = true
                else topDirs.add(trimmed)
            } else {
                topDirs.add(trimmed.substring(0, slash))
            }
        }
        val singleWrapper = !hasRootFile && topDirs.size == 1 &&
            topDirs.first().lowercase() !in RESERVED_ROM_TOP_DIRS
        return if (singleWrapper) {
            val dir = topDirs.first()
            dir to "$dir/"
        } else {
            null to ""
        }
    }

    fun listEntries(file: File, fileNameHint: String = file.name): List<String> {
        return when (val fmt = detectFormat(file, fileNameHint)) {
            Format.ZIP -> listZipEntries(file)
            Format.RAR -> NativeRar.nativeListEntries(file.absolutePath).toList()
            Format.SEVEN_Z -> listSevenZEntries(file)
            Format.TAR, Format.TAR_GZ, Format.TAR_BZ2, Format.TAR_XZ, Format.TAR_ZST ->
                listTarEntries(file, fmt)
            Format.UNKNOWN -> throw IOException(
                "Unsupported archive format (${fileNameHint.ifEmpty { file.name }}). Supported: ZIP, RAR, 7z, TAR."
            )
        }
    }

    fun extract(
        file: File,
        targetDir: File,
        stripPrefix: String = "",
        fileNameHint: String = file.name,
        onProgress: (Int) -> Unit = {}
    ): Int {
        targetDir.mkdirs()
        return when (val fmt = detectFormat(file, fileNameHint)) {
            Format.ZIP -> extractZip(file, targetDir, stripPrefix, onProgress)
            Format.RAR -> NativeRar.nativeExtract(
                file.absolutePath,
                targetDir.absolutePath,
                stripPrefix,
                object : NativeRar.ProgressListener {
                    override fun onProgress(count: Int) = onProgress(count)
                }
            )
            Format.SEVEN_Z -> extractSevenZ(file, targetDir, stripPrefix, onProgress)
            Format.TAR, Format.TAR_GZ, Format.TAR_BZ2, Format.TAR_XZ, Format.TAR_ZST ->
                extractTar(file, fmt, targetDir, stripPrefix, onProgress)
            Format.UNKNOWN -> throw IOException(
                "Unsupported archive format (${fileNameHint.ifEmpty { file.name }}). Supported: ZIP, RAR, 7z, TAR."
            )
        }
    }

    // ---- ZIP (Apache Commons Compress + sequential recovery fallback) ----

    private fun openCommonsZip(file: File): CommonsZipFile {
        return CommonsZipFile.Builder()
            .setFile(file)
            .setIgnoreLocalFileHeader(false)
            .get()
    }

    private fun listZipEntries(file: File): List<String> {
        return try {
            openCommonsZip(file).use { zip ->
                val out = mutableListOf<String>()
                val en = zip.entries
                while (en.hasMoreElements()) {
                    val e = en.nextElement()
                    val norm = e.name.replace('\\', '/').trimStart('/')
                    if (norm.isNotEmpty()) {
                        out.add(if (e.isDirectory && !norm.endsWith("/")) "$norm/" else norm)
                    }
                }
                out
            }
        } catch (e: IOException) {
            listZipEntriesSequential(file)
        }
    }

    private fun listZipEntriesSequential(file: File): List<String> {
        val out = mutableListOf<String>()
        ZipArchiveInputStream(BufferedInputStream(FileInputStream(file), 256 * 1024), "UTF-8", true, true).use { zis ->
            while (true) {
                val e = try {
                    zis.nextEntry
                } catch (io: IOException) {
                    if (out.isNotEmpty()) break else throw io
                } ?: break
                val norm = e.name.replace('\\', '/').trimStart('/')
                if (norm.isNotEmpty()) {
                    out.add(if (e.isDirectory && !norm.endsWith("/")) "$norm/" else norm)
                }
            }
        }
        return out
    }

    private fun extractZip(
        file: File,
        targetDir: File,
        stripPrefix: String,
        onProgress: (Int) -> Unit
    ): Int {
        return try {
            extractZipRandomAccess(file, targetDir, stripPrefix, onProgress)
        } catch (sec: SecurityException) {
            throw sec
        } catch (primaryErr: Exception) {
            // Fallback to sequential local-header scan when Central Directory offsets or extra fields
            // are malformed (the classic cause of "invalid stored block length" on repacked/ZIP64 mods).
            try {
                extractZipSequential(file, targetDir, stripPrefix, onProgress)
            } catch (sec: SecurityException) {
                throw sec
            } catch (fallbackErr: Exception) {
                throw IOException(primaryErr.message ?: fallbackErr.message ?: "ZIP extraction failed", primaryErr)
            }
        }
    }

    private fun extractZipRandomAccess(
        file: File,
        targetDir: File,
        stripPrefix: String,
        onProgress: (Int) -> Unit
    ): Int {
        val canonicalRoot = targetDir.canonicalPath + File.separator
        val buffer = ByteArray(128 * 1024)
        var extracted = 0
        openCommonsZip(file).use { zip ->
            val en = zip.entries
            while (en.hasMoreElements()) {
                val entry: ZipArchiveEntry = en.nextElement()
                val rel = sanitizeRelativeEntry(entry.name, stripPrefix) ?: continue
                val outFile = verifySafeOutput(targetDir, canonicalRoot, rel)
                if (entry.isDirectory) {
                    outFile.mkdirs()
                    continue
                }
                if (!zip.canReadEntryData(entry)) {
                    throw IOException("Unsupported ZIP compression method (${entry.method}) for $rel")
                }
                writeEntryAtomically(outFile, rel, expectedSize = entry.size, expectedCrc = entry.crc, buffer = buffer) {
                    zip.getInputStream(entry)
                }
                extracted++
                if (extracted % 10 == 0) onProgress(extracted)
            }
        }
        onProgress(extracted)
        return extracted
    }

    private fun extractZipSequential(
        file: File,
        targetDir: File,
        stripPrefix: String,
        onProgress: (Int) -> Unit
    ): Int {
        val canonicalRoot = targetDir.canonicalPath + File.separator
        val buffer = ByteArray(128 * 1024)
        var extracted = 0
        ZipArchiveInputStream(BufferedInputStream(FileInputStream(file), 256 * 1024), "UTF-8", true, true).use { zis ->
            while (true) {
                val entry = try {
                    zis.nextEntry
                } catch (io: IOException) {
                    if (extracted > 0) break else throw io
                } ?: break
                val rel = sanitizeRelativeEntry(entry.name, stripPrefix) ?: continue
                val outFile = verifySafeOutput(targetDir, canonicalRoot, rel)
                if (entry.isDirectory) {
                    outFile.mkdirs()
                    continue
                }
                writeStreamAtomically(outFile, rel, zis, expectedSize = entry.size, expectedCrc = entry.crc, buffer = buffer)
                extracted++
                if (extracted % 10 == 0) onProgress(extracted)
            }
        }
        onProgress(extracted)
        return extracted
    }

    // ---- 7-Zip ----

    private fun listSevenZEntries(file: File): List<String> {
        val out = mutableListOf<String>()
        SevenZFile.Builder().setFile(file).get().use { sz ->
            for (entry in sz.entries) {
                val norm = (entry.name ?: "").replace('\\', '/').trimStart('/')
                if (norm.isNotEmpty()) {
                    out.add(if (entry.isDirectory && !norm.endsWith("/")) "$norm/" else norm)
                }
            }
        }
        return out
    }

    private fun extractSevenZ(
        file: File,
        targetDir: File,
        stripPrefix: String,
        onProgress: (Int) -> Unit
    ): Int {
        val canonicalRoot = targetDir.canonicalPath + File.separator
        val buffer = ByteArray(128 * 1024)
        var extracted = 0
        SevenZFile.Builder().setFile(file).get().use { sz ->
            while (true) {
                val entry = sz.nextEntry ?: break
                val rel = sanitizeRelativeEntry(entry.name ?: "", stripPrefix) ?: continue
                val outFile = verifySafeOutput(targetDir, canonicalRoot, rel)
                if (entry.isDirectory) {
                    outFile.mkdirs()
                    continue
                }
                outFile.parentFile?.mkdirs()
                val tmp = File.createTempFile("import-", ".tmp", outFile.parentFile)
                try {
                    FileOutputStream(tmp).use { fos ->
                        var total = 0L
                        while (true) {
                            val n = sz.read(buffer, 0, buffer.size)
                            if (n <= 0) break
                            fos.write(buffer, 0, n)
                            total += n
                        }
                        if (entry.size >= 0 && total != entry.size) {
                            throw IOException("7z size mismatch for $rel ($total != ${entry.size})")
                        }
                    }
                    replaceFileAtomically(tmp, outFile, rel)
                } catch (e: IOException) {
                    throw IOException("$rel — ${e.message}", e)
                } finally {
                    tmp.delete()
                }
                extracted++
                if (extracted % 10 == 0) onProgress(extracted)
            }
        }
        onProgress(extracted)
        return extracted
    }

    // ---- TAR / TAR.GZ / TAR.BZ2 / TAR.XZ / TAR.ZST ----

    private fun openTarStream(file: File, fmt: Format): TarArchiveInputStream {
        val raw: InputStream = BufferedInputStream(FileInputStream(file), 256 * 1024)
        val decompressed: InputStream = when (fmt) {
            Format.TAR -> raw
            Format.TAR_GZ -> GzipCompressorInputStream(raw, true)
            Format.TAR_BZ2 -> BZip2CompressorInputStream(raw, true)
            Format.TAR_XZ -> XZCompressorInputStream(raw, true)
            Format.TAR_ZST -> ZstdCompressorInputStream(raw)
            else -> raw
        }
        return TarArchiveInputStream(decompressed)
    }

    private fun listTarEntries(file: File, fmt: Format): List<String> {
        val out = mutableListOf<String>()
        openTarStream(file, fmt).use { tis ->
            while (true) {
                val entry = tis.nextEntry ?: break
                val norm = entry.name.replace('\\', '/').trimStart('/')
                if (norm.isNotEmpty()) {
                    out.add(if (entry.isDirectory && !norm.endsWith("/")) "$norm/" else norm)
                }
            }
        }
        return out
    }

    private fun extractTar(
        file: File,
        fmt: Format,
        targetDir: File,
        stripPrefix: String,
        onProgress: (Int) -> Unit
    ): Int {
        val canonicalRoot = targetDir.canonicalPath + File.separator
        val buffer = ByteArray(128 * 1024)
        var extracted = 0
        openTarStream(file, fmt).use { tis ->
            while (true) {
                val entry = tis.nextEntry ?: break
                if (entry.isSymbolicLink || entry.isLink) continue
                val rel = sanitizeRelativeEntry(entry.name, stripPrefix) ?: continue
                val outFile = verifySafeOutput(targetDir, canonicalRoot, rel)
                if (entry.isDirectory) {
                    outFile.mkdirs()
                    continue
                }
                writeStreamAtomically(outFile, rel, tis, expectedSize = entry.size, expectedCrc = -1L, buffer = buffer)
                extracted++
                if (extracted % 10 == 0) onProgress(extracted)
            }
        }
        onProgress(extracted)
        return extracted
    }

    // ---- Shared safety & atomic I/O helpers ----

    private fun sanitizeRelativeEntry(rawName: String, stripPrefix: String): String? {
        var rel = rawName.replace('\\', '/').trimStart('/')
        if (stripPrefix.isNotEmpty() && rel.startsWith(stripPrefix)) {
            rel = rel.removePrefix(stripPrefix)
        }
        rel = rel.trimStart('/')
        if (rel.isEmpty() ||
            rel.startsWith("__MACOSX/") ||
            rel.equals(".DS_Store", true) ||
            rel.endsWith("/.DS_Store", true) ||
            rel.endsWith(".dll", true)
        ) {
            return null
        }
        return rel
    }

    private fun verifySafeOutput(targetDir: File, canonicalRoot: String, rel: String): File {
        val outFile = File(targetDir, rel)
        val canon = outFile.canonicalPath
        if (!canon.startsWith(canonicalRoot) && canon != targetDir.canonicalPath) {
            throw SecurityException("Blocked unsafe archive entry: $rel")
        }
        return outFile
    }

    private inline fun writeEntryAtomically(
        outFile: File,
        rel: String,
        expectedSize: Long,
        expectedCrc: Long,
        buffer: ByteArray,
        openStream: () -> InputStream
    ) {
        openStream().use { input ->
            writeStreamAtomically(outFile, rel, input, expectedSize, expectedCrc, buffer)
        }
    }

    private fun writeStreamAtomically(
        outFile: File,
        rel: String,
        input: InputStream,
        expectedSize: Long,
        expectedCrc: Long,
        buffer: ByteArray
    ) {
        outFile.parentFile?.mkdirs()
        val tmp = File.createTempFile("import-", ".tmp", outFile.parentFile)
        try {
            FileOutputStream(tmp).use { fos ->
                val crc = if (expectedCrc >= 0L) CRC32() else null
                var size = 0L
                while (true) {
                    val n = input.read(buffer)
                    if (n < 0) break
                    crc?.update(buffer, 0, n)
                    fos.write(buffer, 0, n)
                    size += n
                }
                if (expectedSize >= 0L && size != expectedSize) {
                    throw IOException("Archive size mismatch for $rel ($size != $expectedSize)")
                }
                if (crc != null && expectedCrc >= 0L && crc.value != expectedCrc) {
                    throw IOException("Archive checksum mismatch for $rel")
                }
            }
            replaceFileAtomically(tmp, outFile, rel)
        } catch (e: IOException) {
            throw IOException("$rel — ${e.message}", e)
        } finally {
            tmp.delete()
        }
    }

    private fun replaceFileAtomically(tmp: File, outFile: File, rel: String) {
        if (outFile.exists() && !outFile.delete()) {
            // Fall through to copy overwrite if FUSE refuses delete-before-rename
        }
        if (tmp.renameTo(outFile)) return
        // Fallback for Android external/FUSE filesystems where renameTo can fail across/over existing files
        FileInputStream(tmp).use { src ->
            FileOutputStream(outFile, false).use { dst ->
                src.copyTo(dst, 128 * 1024)
            }
        }
        if (!outFile.exists()) {
            throw IOException("Cannot replace $rel")
        }
    }
}
