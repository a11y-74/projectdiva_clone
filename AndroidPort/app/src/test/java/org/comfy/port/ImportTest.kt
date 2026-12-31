package org.comfy.port

import org.apache.commons.compress.archivers.sevenz.SevenZOutputFile
import org.apache.commons.compress.archivers.tar.TarArchiveEntry
import org.apache.commons.compress.archivers.tar.TarArchiveOutputStream
import org.apache.commons.compress.archivers.zip.ZipArchiveEntry
import org.apache.commons.compress.archivers.zip.ZipArchiveOutputStream
import org.apache.commons.compress.compressors.bzip2.BZip2CompressorOutputStream
import org.apache.commons.compress.compressors.gzip.GzipCompressorOutputStream
import org.apache.commons.compress.compressors.xz.XZCompressorOutputStream
import java.io.ByteArrayOutputStream
import java.io.FileOutputStream
import java.io.IOException
import java.nio.ByteBuffer
import java.util.zip.ZipEntry
import java.util.zip.ZipFile
import java.util.zip.ZipOutputStream
import org.junit.Assert.*
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

class ImportTest {
    @get:Rule val tmp = TemporaryFolder()

    private fun block(name: String, data: ByteArray) =
        ByteBuffer.allocate(32 + data.size).apply {
            put(name.toByteArray()).putInt(24 + data.size).putShort(24)
            position(20)
            putInt(3000)
            position(32)
            put(data)
        }.array()

    @Test fun videoTracks() {
        val header = block("CRID", byteArrayOf()) + block("@SFA", ByteArray(77))
        for ((signature, type) in listOf(1 to 27, 0x1b3 to 2, 0x444b4946 to 0)) {
            val payload = ByteBuffer.allocate(500).putInt(signature).put(0x67).array()
            val source = header + block("@SFV", payload)
            val file = tmp.newFile()
            assertEquals(type != 0, UsmVideo.extract(source.inputStream(), file))
            val bytes = file.readBytes()
            if (type == 0) assertArrayEquals(payload, bytes) else {
                assertEquals(5 * 188, bytes.size)
                for (i in bytes.indices step 188) assertEquals(0x47, bytes[i].toInt())
                assertEquals(type, bytes[188 + 17].toInt())
                assertArrayEquals(payload.take(162).toByteArray(), bytes.copyOfRange(402, 564))
            }
        }
    }

    @Test fun titleOverlayKeepsUntranslatedSongs() {
        val root = tmp.newFolder()
        root.resolve("pv_db.txt").writeText(
            "pv_001.song_name_en=Old\npv_001.song_file_name=a\npv_002.song_name=Keep\npv_002.song_file_name=b")
        val patch = root.resolve("mods/rom_en_titles/rom").apply { mkdirs() }
        patch.resolve("mod_pv_db.txt").writeText("pv_001.song_name_en=Love is War")
        val songs = LauncherPrefs.scanInstalledMods(root).first().songs
        assertEquals(mapOf(1 to "Love is War", 2 to "Keep"), songs.associate { it.pvId to it.title })
    }

    @Test fun zipDescriptorsAndTraversal() {
        val zip = tmp.newFile()
        val root = tmp.newFolder()
        ZipOutputStream(zip.outputStream()).use { out ->
            for (name in listOf("pack/rom/test", "pack/../outside")) {
                out.putNextEntry(ZipEntry(name))
                out.write(ByteArray(300000) { it.toByte() })
                out.closeEntry()
            }
        }
        ZipFile(zip).use {
            assertThrows(SecurityException::class.java) {
                LauncherPrefs.extractArchive(it, root, "pack/") {}
            }
        }
        assertEquals(300000L, root.resolve("rom/test").length())
        assertFalse(root.resolve("../outside").exists())
    }

    @Test fun archiveExtractorHandlesZipWithCorruptCentralDirectory() {
        // Build a valid ZIP then corrupt its Central Directory signature so random-access ZipFile fails
        // and ArchiveExtractor must recover via sequential ZipArchiveInputStream!
        val zip = tmp.newFile("broken_cd.zip")
        val payload = ByteArray(120_000) { (it * 31).toByte() }
        ZipArchiveOutputStream(zip).use { zos ->
            val e = ZipArchiveEntry("MyMod/rom/mod_pv_db.txt")
            e.extra = byteArrayOf(0x55, 0x54, 0x05, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05)
            zos.putArchiveEntry(e)
            zos.write(payload)
            zos.closeArchiveEntry()
        }
        val bytes = zip.readBytes()
        // Corrupt the End-Of-Central-Directory signature PK\x05\x06 to simulate truncated/damaged CD
        for (i in bytes.size - 22 downTo 0) {
            if (bytes[i] == 0x50.toByte() && bytes[i + 1] == 0x4B.toByte() &&
                bytes[i + 2] == 0x05.toByte() && bytes[i + 3] == 0x06.toByte()
            ) {
                bytes[i] = 0x00
                break
            }
        }
        zip.writeBytes(bytes)

        val entries = ArchiveExtractor.listEntries(zip)
        val (wrapper, strip) = ArchiveExtractor.detectSingleWrapper(entries)
        assertEquals("MyMod", wrapper)
        assertEquals("MyMod/", strip)

        val outDir = tmp.newFolder("zip_recovered")
        val count = ArchiveExtractor.extract(zip, outDir, strip)
        assertEquals(1, count)
        assertArrayEquals(payload, outDir.resolve("rom/mod_pv_db.txt").readBytes())
    }

    @Test fun archiveExtractorHandlesSevenZAndTarVariants() {
        val payload = "pv_900.song_name=Test\n".toByteArray()

        // 1. 7z archive
        val sevenZ = tmp.newFile("pack.7z")
        SevenZOutputFile(sevenZ).use { sz ->
            val e = sz.createArchiveEntry(tmp.newFile("dummy_src"), "CoolMod/rom/mod_pv_db.txt")
            sz.putArchiveEntry(e)
            sz.write(payload)
            sz.closeArchiveEntry()
        }
        assertEquals(ArchiveExtractor.Format.SEVEN_Z, ArchiveExtractor.detectFormat(sevenZ, "renamed.bin"))
        val szEntries = ArchiveExtractor.listEntries(sevenZ, "renamed.bin")
        val (szWrap, szStrip) = ArchiveExtractor.detectSingleWrapper(szEntries)
        assertEquals("CoolMod", szWrap)
        val szOut = tmp.newFolder("out_7z")
        assertEquals(1, ArchiveExtractor.extract(sevenZ, szOut, szStrip, "renamed.bin"))
        assertArrayEquals(payload, szOut.resolve("rom/mod_pv_db.txt").readBytes())

        // 2. tar.gz, tar.xz, tar.bz2
        fun buildTarBytes(): ByteArray {
            val baos = ByteArrayOutputStream()
            TarArchiveOutputStream(baos).use { tos ->
                val e = TarArchiveEntry("TarMod/rom/mod_pv_db.txt")
                e.size = payload.size.toLong()
                tos.putArchiveEntry(e)
                tos.write(payload)
                tos.closeArchiveEntry()
            }
            return baos.toByteArray()
        }
        val tarRaw = buildTarBytes()

        val tgz = tmp.newFile("pack.tgz")
        GzipCompressorOutputStream(FileOutputStream(tgz)).use { it.write(tarRaw) }
        val txz = tmp.newFile("pack.tar.xz")
        XZCompressorOutputStream(FileOutputStream(txz)).use { it.write(tarRaw) }
        val tbz = tmp.newFile("pack.tar.bz2")
        BZip2CompressorOutputStream(FileOutputStream(tbz)).use { it.write(tarRaw) }

        for ((file, expectedFmt) in listOf(
            tgz to ArchiveExtractor.Format.TAR_GZ,
            txz to ArchiveExtractor.Format.TAR_XZ,
            tbz to ArchiveExtractor.Format.TAR_BZ2
        )) {
            assertEquals(expectedFmt, ArchiveExtractor.detectFormat(file, "opaque.dat"))
            val entries = ArchiveExtractor.listEntries(file, "opaque.dat")
            val (_, strip) = ArchiveExtractor.detectSingleWrapper(entries)
            val dest = tmp.newFolder("out_${file.name}")
            assertEquals(1, ArchiveExtractor.extract(file, dest, strip, "opaque.dat"))
            assertArrayEquals(payload, dest.resolve("rom/mod_pv_db.txt").readBytes())
        }
    }

    @Test fun archiveExtractorRejectsHtmlAndStripsExtensions() {
        val html = tmp.newFile("error.zip")
        html.writeText("<!DOCTYPE html><html><body>404 Not Found</body></html>")
        assertThrows(IOException::class.java) {
            ArchiveExtractor.detectFormat(html, "error.zip")
        }
        assertEquals("EnvyPack", ArchiveExtractor.stripArchiveExtension("EnvyPack.rar"))
        assertEquals("EnvyPack", ArchiveExtractor.stripArchiveExtension("EnvyPack.7z"))
        assertEquals("EnvyPack", ArchiveExtractor.stripArchiveExtension("EnvyPack.tar.gz"))
        assertEquals("EnvyPack", ArchiveExtractor.stripArchiveExtension("EnvyPack.tar.xz"))
        assertTrue(ArchiveExtractor.isSupportedArchiveName("mod.rar"))
        assertTrue(ArchiveExtractor.isSupportedArchiveName("mod.7z"))
        assertTrue(ArchiveExtractor.isSupportedArchiveName("mod.tar.gz"))
        assertFalse(ArchiveExtractor.isSupportedArchiveName("readme.txt"))
    }
}
