package org.comfy.port

import android.app.Activity
import android.app.AlertDialog
import android.content.Context
import android.content.Intent
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.net.Uri
import android.os.Handler
import android.os.Looper
import android.text.InputType
import android.util.TypedValue
import android.view.Gravity
import android.view.View
import android.view.ViewGroup
import android.widget.BaseAdapter
import android.widget.Button
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.ListView
import android.widget.ProgressBar
import android.widget.TextView
import android.widget.Toast
import androidx.core.content.FileProvider
import org.json.JSONArray
import org.json.JSONObject
import java.io.BufferedInputStream
import java.io.File
import java.io.FileOutputStream
import java.net.HttpURLConnection
import java.net.URL
import java.util.concurrent.CopyOnWriteArraySet
import java.util.zip.ZipInputStream
import kotlin.concurrent.thread

data class DmaSongPack(
    val id: Int,
    val name: String,
    val author: String,
    val fileName: String,
    val downloadUrl: String
)

enum class DmaQueueItemState {
    QUEUED,
    DOWNLOADING,
    EXTRACTING,
    INSTALLED,
    FAILED
}

data class DmaQueueItemStatus(
    val pack: DmaSongPack,
    val state: DmaQueueItemState,
    val progress: Int = -1,
    val detail: String = ""
)

data class DmaQueueSnapshot(
    val active: DmaQueueItemStatus?,
    val pendingCount: Int,
    val pendingPositionById: Map<Int, Int>,
    val statusById: Map<Int, DmaQueueItemStatus>
)

object DmaStoreHelper {
    private const val DMA_API_BASE = "https://divamodarchive.com/api/v1/posts"
    private const val GITHUB_LATEST_RELEASE = "https://api.github.com/repos/a11y-74/projectdiva_clone/releases/latest"

    private data class QueueJob(
        val appContext: Context,
        val pack: DmaSongPack,
        val modsDir: File,
        val onInstalled: () -> Unit
    )

    private val mainHandler = Handler(Looper.getMainLooper())
    private val queueLock = Any()
    private val pendingQueue = ArrayDeque<QueueJob>()
    private var activeJob: QueueJob? = null
    private val statusById = HashMap<Int, DmaQueueItemStatus>()
    private var workerRunning = false
    private val queueListeners = CopyOnWriteArraySet<() -> Unit>()

    fun addQueueListener(listener: () -> Unit) {
        queueListeners.add(listener)
    }

    fun removeQueueListener(listener: () -> Unit) {
        queueListeners.remove(listener)
    }

    private fun notifyQueueListeners() {
        mainHandler.post {
            for (listener in queueListeners) {
                runCatching { listener() }
            }
        }
    }

    fun getQueueSnapshot(): DmaQueueSnapshot {
        synchronized(queueLock) {
            val active = activeJob?.let { statusById[it.pack.id] }
            val pendingPos = HashMap<Int, Int>()
            pendingQueue.forEachIndexed { index, job ->
                pendingPos[job.pack.id] = index + 1
            }
            return DmaQueueSnapshot(
                active = active,
                pendingCount = pendingQueue.size,
                pendingPositionById = pendingPos,
                statusById = HashMap(statusById)
            )
        }
    }

    fun clearPendingQueue(): Int {
        val removedCount: Int
        synchronized(queueLock) {
            removedCount = pendingQueue.size
            for (job in pendingQueue) {
                if (statusById[job.pack.id]?.state == DmaQueueItemState.QUEUED) {
                    statusById.remove(job.pack.id)
                }
            }
            pendingQueue.clear()
        }
        if (removedCount > 0) notifyQueueListeners()
        return removedCount
    }

    fun safePackFolderName(pack: DmaSongPack): String {
        return pack.name.replace(Regex("[^A-Za-z0-9_\\- ]"), "").trim()
            .ifEmpty { "dma_${pack.id}" }.take(48)
    }

    private fun resolveModsInstallBase(modsDir: File): File {
        return if (modsDir.name.equals("mods", ignoreCase = true)) modsDir
        else File(modsDir, "mods").apply { mkdirs() }
    }

    private fun isPackAlreadyOnDisk(modsDir: File, pack: DmaSongPack): Boolean {
        val name = safePackFolderName(pack)
        val nested = File(resolveModsInstallBase(modsDir), name)
        if (nested.isDirectory && (nested.list()?.isNotEmpty() == true)) return true
        val direct = File(modsDir, name)
        return direct.isDirectory && (direct.list()?.isNotEmpty() == true)
    }

    fun enqueuePack(
        context: Context,
        pack: DmaSongPack,
        modsDir: File,
        onInstalled: () -> Unit
    ): Boolean {
        if (!pack.fileName.lowercase().endsWith(".zip")) {
            mainHandler.post {
                Toast.makeText(
                    context.applicationContext,
                    "${pack.fileName}: поддерживаются только .zip архивы.",
                    Toast.LENGTH_SHORT
                ).show()
            }
            return false
        }

        val appCtx = context.applicationContext
        var position = 0
        var alreadyInQueue = false
        synchronized(queueLock) {
            if (activeJob?.pack?.id == pack.id) {
                alreadyInQueue = true
            } else {
                val existingIdx = pendingQueue.indexOfFirst { it.pack.id == pack.id }
                if (existingIdx >= 0) {
                    alreadyInQueue = true
                    position = existingIdx + 1
                } else {
                    pendingQueue.addLast(QueueJob(appCtx, pack, modsDir, onInstalled))
                    position = pendingQueue.size
                    statusById[pack.id] = DmaQueueItemStatus(
                        pack = pack,
                        state = DmaQueueItemState.QUEUED,
                        progress = -1,
                        detail = "В очереди #$position"
                    )
                    if (!workerRunning) {
                        workerRunning = true
                        startQueueWorkerLocked()
                    }
                }
            }
        }

        if (alreadyInQueue) {
            val msg = if (position > 0) "Уже в очереди (#$position): ${pack.name}"
            else "Уже скачивается: ${pack.name}"
            mainHandler.post { Toast.makeText(appCtx, msg, Toast.LENGTH_SHORT).show() }
            return false
        }

        notifyQueueListeners()
        return true
    }

    private fun startQueueWorkerLocked() {
        thread(name = "DmaDownloadQueueWorker") {
            while (true) {
                val job: QueueJob = synchronized(queueLock) {
                    val next = pendingQueue.removeFirstOrNull()
                    if (next == null) {
                        activeJob = null
                        workerRunning = false
                        notifyQueueListeners()
                        return@thread
                    }
                    activeJob = next
                    statusById[next.pack.id] = DmaQueueItemStatus(
                        pack = next.pack,
                        state = DmaQueueItemState.DOWNLOADING,
                        progress = -1,
                        detail = "Подключение..."
                    )
                    next
                }
                notifyQueueListeners()
                processQueueJob(job)
            }
        }
    }

    private fun updateJobStatus(pack: DmaSongPack, state: DmaQueueItemState, progress: Int, detail: String) {
        synchronized(queueLock) {
            statusById[pack.id] = DmaQueueItemStatus(pack, state, progress, detail)
        }
        notifyQueueListeners()
    }

    private fun processQueueJob(job: QueueJob) {
        val pack = job.pack
        val tmpZip = File(job.appContext.cacheDir, "dma_${pack.id}.zip")
        try {
            val conn = (URL(pack.downloadUrl).openConnection() as HttpURLConnection).apply {
                requestMethod = "GET"
                connectTimeout = 20000
                readTimeout = 30000
                instanceFollowRedirects = true
                setRequestProperty("User-Agent", "ProjectDivaFT-Mobile/1.0")
            }
            val code = conn.responseCode
            if (code !in 200..299) {
                conn.disconnect()
                throw RuntimeException("HTTP $code")
            }
            val total = conn.contentLengthLong
            conn.inputStream.use { input ->
                FileOutputStream(tmpZip).use { output ->
                    val buf = ByteArray(65536)
                    var done = 0L
                    var lastUi = 0L
                    while (true) {
                        val n = input.read(buf)
                        if (n <= 0) break
                        output.write(buf, 0, n)
                        done += n
                        val now = System.currentTimeMillis()
                        if (now - lastUi >= 150) {
                            lastUi = now
                            val mb = done / (1024.0 * 1024.0)
                            val pct = if (total > 0) ((done * 100L) / total).toInt().coerceIn(0, 100) else -1
                            val detail = if (pct >= 0) {
                                String.format("%d%% (%.1f / %.1f MB)", pct, mb, total / (1024.0 * 1024.0))
                            } else {
                                String.format("%.1f MB", mb)
                            }
                            updateJobStatus(pack, DmaQueueItemState.DOWNLOADING, pct, detail)
                        }
                    }
                }
            }
            conn.disconnect()

            updateJobStatus(pack, DmaQueueItemState.EXTRACTING, -1, "Распаковка...")
            val destDir = File(resolveModsInstallBase(job.modsDir), safePackFolderName(pack)).apply { mkdirs() }
            val destCanon = destDir.canonicalPath
            var count = 0
            var lastUi = 0L
            ZipInputStream(BufferedInputStream(tmpZip.inputStream())).use { zis ->
                val buf = ByteArray(65536)
                while (true) {
                    val entry = zis.nextEntry ?: break
                    val cleanName = entry.name.replace('\\', '/').trimStart('/')
                    if (cleanName.isEmpty() || cleanName.contains("..")) {
                        zis.closeEntry()
                        continue
                    }
                    val outFile = File(destDir, cleanName)
                    if (!outFile.canonicalPath.startsWith(destCanon)) {
                        zis.closeEntry()
                        continue
                    }
                    if (entry.isDirectory) {
                        outFile.mkdirs()
                    } else {
                        outFile.parentFile?.mkdirs()
                        FileOutputStream(outFile).use { fos ->
                            while (true) {
                                val r = zis.read(buf)
                                if (r <= 0) break
                                fos.write(buf, 0, r)
                            }
                        }
                        count++
                        val now = System.currentTimeMillis()
                        if (count % 25 == 0 && now - lastUi >= 150) {
                            lastUi = now
                            updateJobStatus(pack, DmaQueueItemState.EXTRACTING, -1, "Распаковано $count файлов...")
                        }
                    }
                    zis.closeEntry()
                }
            }
            tmpZip.delete()
            updateJobStatus(pack, DmaQueueItemState.INSTALLED, 100, "Установлено ($count файлов)")
            mainHandler.post {
                Toast.makeText(job.appContext, "Установлен: ${pack.name}", Toast.LENGTH_SHORT).show()
                runCatching { job.onInstalled() }
            }
        } catch (e: Exception) {
            tmpZip.delete()
            val err = e.message ?: "Ошибка сети"
            updateJobStatus(pack, DmaQueueItemState.FAILED, -1, err)
            mainHandler.post {
                Toast.makeText(job.appContext, "Ошибка ${pack.name}: $err", Toast.LENGTH_LONG).show()
            }
        }
    }

    private fun httpGetString(urlStr: String, accept: String = "application/json"): String {
        val conn = (URL(urlStr).openConnection() as HttpURLConnection).apply {
            requestMethod = "GET"
            connectTimeout = 15000
            readTimeout = 20000
            instanceFollowRedirects = true
            setRequestProperty("User-Agent", "ProjectDivaFT-Mobile/1.0")
            setRequestProperty("Accept", accept)
        }
        try {
            val code = conn.responseCode
            val stream = if (code in 200..299) conn.inputStream else conn.errorStream
            val body = stream?.bufferedReader()?.use { it.readText() } ?: ""
            if (code !in 200..299) throw RuntimeException("HTTP $code")
            return body
        } finally {
            conn.disconnect()
        }
    }

    fun fetchSongPacks(offset: Int = 0, query: String = ""): List<DmaSongPack> {
        val raw = httpGetString("$DMA_API_BASE?limit=80&offset=$offset")
        val arr = JSONArray(raw)
        val q = query.trim().lowercase()
        val out = mutableListOf<DmaSongPack>()
        for (i in 0 until arr.length()) {
            val obj = arr.optJSONObject(i) ?: continue
            val postType = obj.optString("post_type", "")
            if (!postType.equals("Song", ignoreCase = true)) continue
            val id = obj.optInt("id", -1)
            val name = obj.optString("name", "").trim()
            if (id < 0 || name.isEmpty()) continue
            val files = obj.optJSONArray("files") ?: continue
            val fileNames = obj.optJSONArray("file_names")
            var chosenUrl = ""
            var chosenFile = ""
            for (f in 0 until files.length()) {
                val u = files.optString(f, "")
                val fn = fileNames?.optString(f, "") ?: ""
                if (u.isEmpty()) continue
                if (fn.lowercase().endsWith(".zip")) {
                    chosenUrl = u
                    chosenFile = fn
                    break
                }
                if (chosenUrl.isEmpty()) {
                    chosenUrl = u
                    chosenFile = fn.ifEmpty { "dma_$id.zip" }
                }
            }
            if (chosenUrl.isEmpty()) continue
            val authorsArr = obj.optJSONArray("authors")
            val author = if (authorsArr != null && authorsArr.length() > 0) {
                authorsArr.optJSONObject(0)?.optString("display_name", "") ?: ""
            } else ""
            if (q.isNotEmpty() && !name.lowercase().contains(q) && !author.lowercase().contains(q))
                continue
            out.add(DmaSongPack(id, name, author, chosenFile, chosenUrl))
        }
        return out
    }

    fun showDmaStoreDialog(
        activity: Activity,
        modsDir: File,
        onInstalled: () -> Unit
    ) {
        val density = activity.resources.displayMetrics.density
        fun dp(v: Int): Int = (v * density).toInt()

        var currentOffset = 0
        var currentQuery = ""
        var fetchGeneration = 0
        val loadedPacks = mutableListOf<DmaSongPack>()

        val root = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(14), dp(10), dp(14), dp(6))
        }

        // ---- Live Queue Status Banner inside dialog ----
        val queueBox = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            background = GradientDrawable().apply {
                cornerRadius = dp(10).toFloat()
                setColor(Color.parseColor("#180288D1"))
                setStroke(dp(1), Color.parseColor("#550288D1"))
            }
            setPadding(dp(10), dp(8), dp(10), dp(8))
            visibility = View.GONE
        }
        val queueTopRow = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        val queueSummaryText = TextView(activity).apply {
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            setTextColor(Color.parseColor("#0277BD"))
        }
        val clearQueueBtn = TextView(activity).apply {
            text = "Очистить"
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            setTextColor(Color.parseColor("#C62828"))
            setPadding(dp(10), dp(2), dp(2), dp(2))
            visibility = View.GONE
            setOnClickListener {
                val cleared = clearPendingQueue()
                if (cleared > 0) {
                    Toast.makeText(activity, "Удалено из очереди: $cleared", Toast.LENGTH_SHORT).show()
                }
            }
        }
        queueTopRow.addView(queueSummaryText, LinearLayout.LayoutParams(0, -2, 1f))
        queueTopRow.addView(clearQueueBtn, LinearLayout.LayoutParams(-2, -2))
        val queueProgress = ProgressBar(activity, null, android.R.attr.progressBarStyleHorizontal).apply {
            max = 100
            isIndeterminate = true
        }
        queueBox.addView(queueTopRow, LinearLayout.LayoutParams(-1, -2))
        queueBox.addView(queueProgress, LinearLayout.LayoutParams(-1, -2).apply { topMargin = dp(4) })
        root.addView(queueBox, LinearLayout.LayoutParams(-1, -2).apply { bottomMargin = dp(8) })

        // ---- Inline Search Bar ----
        val searchRow = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        val searchInput = EditText(activity).apply {
            hint = "Поиск пака или автора..."
            inputType = InputType.TYPE_CLASS_TEXT
            setSingleLine(true)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f)
        }
        val searchBtn = Button(activity).apply {
            text = "Найти"
            isAllCaps = false
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f)
            minimumHeight = dp(38)
        }
        searchRow.addView(searchInput, LinearLayout.LayoutParams(0, -2, 1f).apply { marginEnd = dp(6) })
        searchRow.addView(searchBtn, LinearLayout.LayoutParams(-2, -2))
        root.addView(searchRow, LinearLayout.LayoutParams(-1, -2).apply { bottomMargin = dp(6) })

        // ---- Hint / Page Loading Indicator ----
        val pageStatusText = TextView(activity).apply {
            text = "Загрузка списка с divamodarchive.com..."
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
            setPadding(dp(2), dp(2), dp(2), dp(6))
        }
        root.addView(pageStatusText, LinearLayout.LayoutParams(-1, -2))

        // ---- Non-blocking Multi-Tap Song Pack List ----
        val adapter = object : BaseAdapter() {
            override fun getCount(): Int = loadedPacks.size
            override fun getItem(position: Int): DmaSongPack = loadedPacks[position]
            override fun getItemId(position: Int): Long = loadedPacks[position].id.toLong()

            override fun getView(position: Int, convertView: View?, parent: ViewGroup?): View {
                val row: LinearLayout
                val titleTv: TextView
                val subTv: TextView
                val badgeTv: TextView

                if (convertView is LinearLayout && convertView.tag is Array<*>) {
                    row = convertView
                    @Suppress("UNCHECKED_CAST")
                    val views = convertView.tag as Array<TextView>
                    titleTv = views[0]
                    subTv = views[1]
                    badgeTv = views[2]
                } else {
                    row = LinearLayout(activity).apply {
                        orientation = LinearLayout.VERTICAL
                        setPadding(dp(8), dp(9), dp(8), dp(9))
                    }
                    titleTv = TextView(activity).apply {
                        setTextSize(TypedValue.COMPLEX_UNIT_SP, 14.5f)
                        typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
                    }
                    subTv = TextView(activity).apply {
                        setTextSize(TypedValue.COMPLEX_UNIT_SP, 11.5f)
                        alpha = 0.78f
                    }
                    badgeTv = TextView(activity).apply {
                        setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
                        typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
                        setPadding(0, dp(3), 0, 0)
                    }
                    row.addView(titleTv)
                    row.addView(subTv)
                    row.addView(badgeTv)
                    row.tag = arrayOf(titleTv, subTv, badgeTv)
                }

                val pack = loadedPacks[position]
                val snap = getQueueSnapshot()
                val st = snap.statusById[pack.id]
                val pendingPos = snap.pendingPositionById[pack.id]
                val isZip = pack.fileName.lowercase().endsWith(".zip")
                val tag = if (isZip) "ZIP" else pack.fileName.substringAfterLast('.', "?").uppercase()

                titleTv.text = pack.name
                subTv.text = "${if (pack.author.isNotEmpty()) "by ${pack.author} • " else ""}[$tag] ${pack.fileName}"

                when {
                    st?.state == DmaQueueItemState.DOWNLOADING -> {
                        badgeTv.text = "⬇ Загрузка: ${st.detail}"
                        badgeTv.setTextColor(Color.parseColor("#0288D1"))
                    }
                    st?.state == DmaQueueItemState.EXTRACTING -> {
                        badgeTv.text = "📦 ${st.detail}"
                        badgeTv.setTextColor(Color.parseColor("#EF6C00"))
                    }
                    pendingPos != null || st?.state == DmaQueueItemState.QUEUED -> {
                        val posText = if (pendingPos != null) "#$pendingPos" else ""
                        badgeTv.text = "⏳ В очереди $posText"
                        badgeTv.setTextColor(Color.parseColor("#5E35B1"))
                    }
                    st?.state == DmaQueueItemState.INSTALLED || isPackAlreadyOnDisk(modsDir, pack) -> {
                        badgeTv.text = "✓ Установлено (нажмите, чтобы переустановить)"
                        badgeTv.setTextColor(Color.parseColor("#2E7D32"))
                    }
                    st?.state == DmaQueueItemState.FAILED -> {
                        badgeTv.text = "✕ Ошибка: ${st.detail} (нажмите для повтора)"
                        badgeTv.setTextColor(Color.parseColor("#C62828"))
                    }
                    !isZip -> {
                        badgeTv.text = "Не ZIP архив (автоустановка недоступна)"
                        badgeTv.setTextColor(Color.parseColor("#757575"))
                    }
                    else -> {
                        badgeTv.text = "+ Нажмите, чтобы добавить в очередь"
                        badgeTv.setTextColor(Color.parseColor("#00796B"))
                    }
                }
                return row
            }
        }

        val listView = ListView(activity).apply {
            this.adapter = adapter
            setOnItemClickListener { _, _, position, _ ->
                if (position in loadedPacks.indices) {
                    val pack = loadedPacks[position]
                    if (enqueuePack(activity, pack, modsDir, onInstalled)) {
                        adapter.notifyDataSetChanged()
                    }
                }
            }
        }
        val listHeight = (activity.resources.displayMetrics.heightPixels * 0.48f).toInt().coerceIn(dp(220), dp(420))
        root.addView(listView, LinearLayout.LayoutParams(-1, listHeight))

        val dialog = AlertDialog.Builder(activity)
            .setTitle("DMA Song Packs — очередь загрузок")
            .setView(root)
            .setPositiveButton("След. стр.", null)
            .setNeutralButton("Пред. стр.", null)
            .setNegativeButton("Закрыть", null)
            .create()

        fun refreshQueueUi() {
            if (activity.isFinishing || activity.isDestroyed) return
            val snap = getQueueSnapshot()
            val active = snap.active
            if (active != null || snap.pendingCount > 0) {
                queueBox.visibility = View.VISIBLE
                clearQueueBtn.visibility = if (snap.pendingCount > 0) View.VISIBLE else View.GONE
                val activeText = when (active?.state) {
                    DmaQueueItemState.DOWNLOADING -> "Загрузка: ${active.pack.name} (${active.detail})"
                    DmaQueueItemState.EXTRACTING -> "Распаковка: ${active.pack.name} (${active.detail})"
                    else -> "Подготовка очереди..."
                }
                val suffix = if (snap.pendingCount > 0) "\nВ очереди ещё: ${snap.pendingCount}" else ""
                queueSummaryText.text = activeText + suffix
                if (active?.state == DmaQueueItemState.DOWNLOADING && active.progress >= 0) {
                    queueProgress.isIndeterminate = false
                    queueProgress.progress = active.progress
                } else {
                    queueProgress.isIndeterminate = true
                }
            } else {
                queueBox.visibility = View.GONE
            }
            adapter.notifyDataSetChanged()
        }

        fun loadPage(offset: Int, query: String) {
            val gen = ++fetchGeneration
            pageStatusText.text = "Загрузка страницы ${offset / 80 + 1}..."
            thread(name = "DmaFetch") {
                try {
                    val fetched = fetchSongPacks(offset, query)
                    activity.runOnUiThread {
                        if (gen != fetchGeneration || activity.isFinishing || activity.isDestroyed || !dialog.isShowing) {
                            return@runOnUiThread
                        }
                        loadedPacks.clear()
                        loadedPacks.addAll(fetched)
                        adapter.notifyDataSetChanged()
                        listView.setSelection(0)
                        val qLabel = if (query.isNotEmpty()) " • поиск: \"$query\"" else ""
                        pageStatusText.text = if (fetched.isEmpty()) {
                            "На этой странице ничего не найдено (стр. ${offset / 80 + 1}$qLabel). Попробуйте След. стр."
                        } else {
                            "Стр. ${offset / 80 + 1}$qLabel • Нажимайте на паки — они добавятся в очередь"
                        }
                    }
                } catch (e: Exception) {
                    activity.runOnUiThread {
                        if (gen != fetchGeneration || activity.isFinishing || activity.isDestroyed || !dialog.isShowing) {
                            return@runOnUiThread
                        }
                        pageStatusText.text = "Ошибка загрузки списка: ${e.message}"
                    }
                }
            }
        }

        searchBtn.setOnClickListener {
            currentQuery = searchInput.text.toString().trim()
            currentOffset = 0
            loadPage(currentOffset, currentQuery)
        }

        val queueListener: () -> Unit = { refreshQueueUi() }
        dialog.setOnShowListener {
            addQueueListener(queueListener)
            refreshQueueUi()
            dialog.getButton(AlertDialog.BUTTON_POSITIVE)?.setOnClickListener {
                currentOffset += 80
                loadPage(currentOffset, currentQuery)
            }
            dialog.getButton(AlertDialog.BUTTON_NEUTRAL)?.setOnClickListener {
                if (currentOffset >= 80) {
                    currentOffset -= 80
                    loadPage(currentOffset, currentQuery)
                } else {
                    Toast.makeText(activity, "Это первая страница", Toast.LENGTH_SHORT).show()
                }
            }
            loadPage(0, "")
        }
        dialog.setOnDismissListener {
            removeQueueListener(queueListener)
        }
        dialog.show()
    }

    fun checkGitHubUpdate(activity: Activity, silentIfUpToDate: Boolean) {
        thread(name = "GitHubUpdateCheck") {
            try {
                val raw = httpGetString(GITHUB_LATEST_RELEASE, "application/vnd.github+json")
                val rel = JSONObject(raw)
                val tag = rel.optString("tag_name", "").trim()
                val title = rel.optString("name", tag).ifEmpty { tag }
                val body = rel.optString("body", "").take(600)
                val assets = rel.optJSONArray("assets") ?: JSONArray()
                var apkUrl = ""
                var apkName = ""
                var apkSize = 0L
                for (i in 0 until assets.length()) {
                    val a = assets.optJSONObject(i) ?: continue
                    val n = a.optString("name", "")
                    if (n.lowercase().endsWith(".apk")) {
                        apkUrl = a.optString("browser_download_url", "")
                        apkName = n
                        apkSize = a.optLong("size", 0L)
                        break
                    }
                }
                val prefs = activity.getSharedPreferences("project_diva_ft_updater", Context.MODE_PRIVATE)
                val installedTag = prefs.getString("installed_tag", "") ?: ""
                val pkgVersion = runCatching {
                    activity.packageManager.getPackageInfo(activity.packageName, 0).versionName ?: ""
                }.getOrDefault("")

                val hasNewer = tag.isNotEmpty() && apkUrl.isNotEmpty() &&
                    tag != installedTag && tag.trimStart('v') != pkgVersion.trimStart('v')

                activity.runOnUiThread {
                    if (activity.isFinishing || activity.isDestroyed) return@runOnUiThread
                    if (!hasNewer) {
                        if (!silentIfUpToDate) {
                            val msg = if (apkUrl.isEmpty()) "Latest release ($tag) has no APK attached."
                            else "Already up to date ($tag)."
                            Toast.makeText(activity, msg, Toast.LENGTH_LONG).show()
                        }
                        return@runOnUiThread
                    }
                    val sizeMb = if (apkSize > 0) String.format(" (%.1f MB)", apkSize / (1024.0 * 1024.0)) else ""
                    AlertDialog.Builder(activity)
                        .setTitle("Update available: $title")
                        .setMessage("Release: $tag\nFile: $apkName$sizeMb\n\n$body")
                        .setPositiveButton("Download & Install") { _, _ ->
                            downloadAndInstallApk(activity, apkUrl, tag)
                        }
                        .setNegativeButton("Later", null)
                        .show()
                }
            } catch (e: Exception) {
                if (!silentIfUpToDate) {
                    activity.runOnUiThread {
                        if (!activity.isFinishing && !activity.isDestroyed)
                            Toast.makeText(activity, "Update check failed: ${e.message}", Toast.LENGTH_LONG).show()
                    }
                }
            }
        }
    }

    private fun downloadAndInstallApk(activity: Activity, apkUrl: String, tag: String) {
        val box = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            val pad = (20 * activity.resources.displayMetrics.density).toInt()
            setPadding(pad, pad, pad, pad)
        }
        val statusText = TextView(activity).apply { text = "Downloading APK update ($tag)..." }
        val bar = ProgressBar(activity, null, android.R.attr.progressBarStyleHorizontal).apply {
            isIndeterminate = true
            max = 100
        }
        box.addView(statusText)
        box.addView(bar)
        val dlg = AlertDialog.Builder(activity)
            .setTitle("Updating Project Diva FT")
            .setView(box)
            .setCancelable(false)
            .show()

        thread(name = "ApkDownload") {
            val outApk = File(activity.externalCacheDir ?: activity.cacheDir, "ProjectDivaFT-update.apk")
            try {
                val conn = (URL(apkUrl).openConnection() as HttpURLConnection).apply {
                    requestMethod = "GET"
                    connectTimeout = 20000
                    readTimeout = 30000
                    instanceFollowRedirects = true
                    setRequestProperty("User-Agent", "ProjectDivaFT-Mobile/1.0")
                }
                val code = conn.responseCode
                if (code !in 200..299) {
                    conn.disconnect()
                    throw RuntimeException("HTTP $code")
                }
                val total = conn.contentLengthLong
                conn.inputStream.use { input ->
                    FileOutputStream(outApk).use { output ->
                        val buf = ByteArray(65536)
                        var done = 0L
                        var lastUi = 0L
                        while (true) {
                            val n = input.read(buf)
                            if (n <= 0) break
                            output.write(buf, 0, n)
                            done += n
                            val now = System.currentTimeMillis()
                            if (now - lastUi >= 150) {
                                lastUi = now
                                val pct = if (total > 0) ((done * 100L) / total).toInt().coerceIn(0, 100) else -1
                                activity.runOnUiThread {
                                    if (pct >= 0) {
                                        bar.isIndeterminate = false
                                        bar.progress = pct
                                        statusText.text = String.format("Downloading update: %d%% (%.1f MB)", pct, done / (1024.0 * 1024.0))
                                    }
                                }
                            }
                        }
                    }
                }
                conn.disconnect()
                activity.getSharedPreferences("project_diva_ft_updater", Context.MODE_PRIVATE)
                    .edit().putString("installed_tag", tag).apply()
                val uri: Uri = FileProvider.getUriForFile(activity, "${activity.packageName}.updater", outApk)
                val install = Intent(Intent.ACTION_VIEW).apply {
                    setDataAndType(uri, "application/vnd.android.package-archive")
                    addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_ACTIVITY_NEW_TASK)
                }
                activity.runOnUiThread {
                    dlg.dismiss()
                    activity.startActivity(install)
                }
            } catch (e: Exception) {
                activity.runOnUiThread {
                    dlg.dismiss()
                    Toast.makeText(activity, "APK update failed: ${e.message}", Toast.LENGTH_LONG).show()
                }
            }
        }
    }
}
