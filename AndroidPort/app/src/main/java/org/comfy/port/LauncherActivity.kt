package org.comfy.port

import android.app.AlertDialog
import android.content.Intent
import android.content.res.ColorStateList
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.net.Uri
import android.os.Bundle
import android.util.TypedValue
import android.view.Gravity
import android.view.View
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.TextView
import androidx.activity.result.contract.ActivityResultContracts
import androidx.appcompat.app.AppCompatActivity
import androidx.core.content.ContextCompat
import androidx.core.view.ViewCompat
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.widget.NestedScrollView
import com.google.android.material.button.MaterialButton
import com.google.android.material.card.MaterialCardView
import com.google.android.material.color.DynamicColors
import com.google.android.material.color.MaterialColors
import com.google.android.material.progressindicator.LinearProgressIndicator
import com.google.android.material.snackbar.Snackbar
import kotlin.concurrent.thread

/**
 * Material You (Material 3) launcher for Project Diva FT.
 * - Assets: import ProjectDivaFT_Assets.zip directly into the app's game directory.
 * - Mods: multi-select mod ZIP installation + hierarchical expandable mod/song/difficulty browser.
 * - Credits: quwerix & samyuu (GPLv3).
 */
class LauncherActivity : AppCompatActivity() {

    private lateinit var rootView: View
    private lateinit var assetsCard: MaterialCardView
    private lateinit var assetsBadge: TextView
    private lateinit var assetsPathText: TextView
    private lateinit var modsBadge: TextView
    private lateinit var modsHierarchyContainer: LinearLayout
    private lateinit var progressBar: LinearProgressIndicator
    private lateinit var progressText: TextView
    private lateinit var dmaQueueCard: MaterialCardView
    private lateinit var dmaQueueTitle: TextView
    private lateinit var dmaQueueDetail: TextView
    private lateinit var dmaQueueBar: LinearProgressIndicator
    private lateinit var dmaQueueClearBtn: TextView
    private lateinit var launchButton: MaterialButton
    private val interactiveButtons = mutableListOf<MaterialButton>()
    private val expandedMods = mutableSetOf<String>()
    private val dmaQueueListener: () -> Unit = { updateDmaQueueBanner() }

    @Volatile
    private var busy = false

    private val pickAssetsZip = registerForActivityResult(
        ActivityResultContracts.OpenDocument()
    ) { uri -> if (uri != null) importAssetsZip(uri) }

    private val pickModsZips = registerForActivityResult(
        ActivityResultContracts.OpenMultipleDocuments()
    ) { uris -> if (uris.isNotEmpty()) importModZips(uris) }

    override fun onCreate(savedInstanceState: Bundle?) {
        DynamicColors.applyToActivityIfAvailable(this)
        super.onCreate(savedInstanceState)
        WindowCompat.setDecorFitsSystemWindows(window, false)
        setContentView(buildUi())
        refreshStatus()
        DmaStoreHelper.addQueueListener(dmaQueueListener)
        updateDmaQueueBanner()
        DmaStoreHelper.checkGitHubUpdate(this, silentIfUpToDate = true)
    }

    override fun onDestroy() {
        DmaStoreHelper.removeQueueListener(dmaQueueListener)
        super.onDestroy()
    }

    override fun onResume() {
        super.onResume()
        if (!busy) refreshStatus()
        updateDmaQueueBanner()
    }

    private fun dp(v: Int): Int = (v * resources.displayMetrics.density).toInt()

    private fun themeColor(attr: Int, fallbackRes: Int): Int =
        MaterialColors.getColor(this, attr, ContextCompat.getColor(this, fallbackRes))

    private fun buildUi(): View {
        val surfaceBg = themeColor(android.R.attr.colorBackground, R.color.md_theme_surface)
        val surfaceContainer = themeColor(
            com.google.android.material.R.attr.colorSurfaceContainerLow,
            R.color.md_theme_surfaceVariant
        )
        val onSurface = themeColor(
            com.google.android.material.R.attr.colorOnSurface,
            R.color.md_theme_onSurface
        )
        val onSurfaceVariant = themeColor(
            com.google.android.material.R.attr.colorOnSurfaceVariant,
            R.color.md_theme_onSurfaceVariant
        )
        val outlineVariant = themeColor(
            com.google.android.material.R.attr.colorOutlineVariant,
            R.color.md_theme_surfaceVariant
        )
        val secondaryContainer = themeColor(
            com.google.android.material.R.attr.colorSecondaryContainer,
            R.color.md_theme_secondaryContainer
        )
        val onSecondaryContainer = themeColor(
            com.google.android.material.R.attr.colorOnSecondaryContainer,
            R.color.md_theme_onSecondaryContainer
        )

        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(surfaceBg)
        }
        rootView = root

        val scroll = NestedScrollView(this).apply {
            isFillViewport = true
        }
        val container = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(16), dp(12), dp(16), dp(12))
        }
        scroll.addView(container, LinearLayout.LayoutParams(-1, -2))
        root.addView(scroll, LinearLayout.LayoutParams(-1, 0, 1f))

        // Sticky bottom Launch bar (ALWAYS visible on screen!)
        val bottomDivider = View(this).apply { setBackgroundColor(outlineVariant) }
        root.addView(bottomDivider, LinearLayout.LayoutParams(-1, dp(1)))

        val bottomBar = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(surfaceBg)
            setPadding(dp(16), dp(10), dp(16), dp(14))
        }
        launchButton = MaterialButton(this).apply {
            text = getString(R.string.launcher_btn_launch)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 16f)
            cornerRadius = dp(26)
            isAllCaps = false
            minimumHeight = dp(52)
            setOnClickListener { onLaunchClicked() }
            interactiveButtons.add(this)
        }
        bottomBar.addView(launchButton, LinearLayout.LayoutParams(-1, dp(52)))
        root.addView(bottomBar, LinearLayout.LayoutParams(-1, -2))

        ViewCompat.setOnApplyWindowInsetsListener(root) { _, insets ->
            val bars = insets.getInsets(WindowInsetsCompat.Type.systemBars())
            container.setPadding(
                dp(16) + bars.left,
                dp(10) + bars.top,
                dp(16) + bars.right,
                dp(12)
            )
            bottomBar.setPadding(
                dp(16) + bars.left,
                dp(10),
                dp(16) + bars.right,
                dp(12) + bars.bottom
            )
            insets
        }

        // ---- Compact Header: Logo + Title on one tight row ----
        val header = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(dp(4), dp(2), dp(4), dp(10))
        }
        val logo = ImageView(this).apply {
            setImageResource(R.drawable.launcher_logo)
            scaleType = ImageView.ScaleType.FIT_CENTER
            adjustViewBounds = true
            maxHeight = dp(38)
            maxWidth = dp(110)
        }
        header.addView(logo, LinearLayout.LayoutParams(-2, dp(38)).apply {
            marginEnd = dp(10)
        })
        header.addView(TextView(this).apply {
            text = getString(R.string.launcher_title)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 18f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            setTextColor(onSurface)
        })
        container.addView(header)

        // ---- Progress Bar (shown during ZIP extraction / shader compile) ----
        progressBar = LinearProgressIndicator(this).apply {
            isIndeterminate = true
            visibility = View.GONE
            trackCornerRadius = dp(6)
        }
        progressText = TextView(this).apply {
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f)
            setTextColor(onSurfaceVariant)
            setPadding(dp(4), dp(4), dp(4), dp(10))
            visibility = View.GONE
        }
        container.addView(progressBar, LinearLayout.LayoutParams(-1, -2))
        container.addView(progressText, LinearLayout.LayoutParams(-1, -2))

        // ---- Compact Live DMA Download Queue Card (visible while queue is active) ----
        dmaQueueCard = MaterialCardView(this).apply {
            radius = dp(16).toFloat()
            cardElevation = 0f
            setCardBackgroundColor(surfaceContainer)
            strokeWidth = dp(1)
            strokeColor = outlineVariant
            visibility = View.GONE
        }
        val queueInner = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(14), dp(10), dp(14), dp(10))
        }
        val queueHeader = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        dmaQueueTitle = TextView(this).apply {
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            setTextColor(onSurface)
        }
        dmaQueueClearBtn = TextView(this).apply {
            text = "Очистить"
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            setTextColor(ContextCompat.getColor(this@LauncherActivity, R.color.status_warn))
            setPadding(dp(10), dp(2), dp(2), dp(2))
            visibility = View.GONE
            setOnClickListener {
                val cleared = DmaStoreHelper.clearPendingQueue()
                if (cleared > 0) {
                    Snackbar.make(rootView, "Удалено из очереди: $cleared", Snackbar.LENGTH_SHORT).show()
                }
            }
        }
        queueHeader.addView(dmaQueueTitle, LinearLayout.LayoutParams(0, -2, 1f))
        queueHeader.addView(dmaQueueClearBtn, LinearLayout.LayoutParams(-2, -2))
        dmaQueueDetail = TextView(this).apply {
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
            setTextColor(onSurfaceVariant)
            setPadding(0, dp(2), 0, dp(6))
        }
        dmaQueueBar = LinearProgressIndicator(this).apply {
            isIndeterminate = true
            max = 100
            trackCornerRadius = dp(6)
        }
        queueInner.addView(queueHeader, LinearLayout.LayoutParams(-1, -2))
        queueInner.addView(dmaQueueDetail, LinearLayout.LayoutParams(-1, -2))
        queueInner.addView(dmaQueueBar, LinearLayout.LayoutParams(-1, -2))
        dmaQueueCard.addView(queueInner, LinearLayout.LayoutParams(-1, -2))
        container.addView(dmaQueueCard, LinearLayout.LayoutParams(-1, -2).apply {
            bottomMargin = dp(10)
        })

        fun makeCard(): Pair<MaterialCardView, LinearLayout> {
            val card = MaterialCardView(this).apply {
                radius = dp(18).toFloat()
                cardElevation = 0f
                setCardBackgroundColor(surfaceContainer)
                strokeWidth = dp(1)
                strokeColor = outlineVariant
                useCompatPadding = false
            }
            val inner = LinearLayout(this).apply {
                orientation = LinearLayout.VERTICAL
                setPadding(dp(14), dp(12), dp(14), dp(12))
            }
            card.addView(inner, LinearLayout.LayoutParams(-1, -2))
            container.addView(card, LinearLayout.LayoutParams(-1, -2).apply {
                bottomMargin = dp(10)
            })
            return card to inner
        }

        fun makeBadge(): TextView = TextView(this).apply {
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 11.5f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            setPadding(dp(10), dp(4), dp(10), dp(4))
        }

        fun makeTonalButton(label: String, compact: Boolean = false, onClick: () -> Unit): MaterialButton {
            return MaterialButton(this, null, com.google.android.material.R.attr.materialButtonStyle).apply {
                text = label
                setTextSize(TypedValue.COMPLEX_UNIT_SP, if (compact) 12.5f else 13.5f)
                cornerRadius = dp(18)
                isAllCaps = false
                minimumHeight = dp(if (compact) 40 else 44)
                insetTop = dp(2)
                insetBottom = dp(2)
                backgroundTintList = ColorStateList.valueOf(secondaryContainer)
                setTextColor(onSecondaryContainer)
                setOnClickListener { if (!busy) onClick() }
                interactiveButtons.add(this)
            }
        }

        // ---- Card 1: Game Assets (auto-hidden once assets are installed!) ----
        val (aCard, assetsInner) = makeCard()
        assetsCard = aCard
        val assetsHeaderRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        assetsHeaderRow.addView(TextView(this).apply {
            text = getString(R.string.launcher_assets_title)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 16f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            setTextColor(onSurface)
        }, LinearLayout.LayoutParams(0, -2, 1f))
        assetsBadge = makeBadge()
        assetsHeaderRow.addView(assetsBadge, LinearLayout.LayoutParams(-2, -2))
        assetsInner.addView(assetsHeaderRow, LinearLayout.LayoutParams(-1, -2).apply {
            bottomMargin = dp(6)
        })
        assetsInner.addView(TextView(this).apply {
            text = getString(R.string.launcher_assets_desc)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f)
            setTextColor(onSurfaceVariant)
            setLineSpacing(dp(1).toFloat(), 1.0f)
        })
        assetsPathText = TextView(this).apply {
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 11f)
            setTextColor(onSurfaceVariant)
            setPadding(0, dp(4), 0, dp(8))
        }
        assetsInner.addView(assetsPathText)
        assetsInner.addView(
            makeTonalButton(getString(R.string.launcher_btn_import_assets_zip)) {
                pickAssetsZip.launch(arrayOf("application/zip", "application/octet-stream", "*/*"))
            },
            LinearLayout.LayoutParams(-1, -2)
        )

        // ---- Card 2: Compact Mods Card ----
        val (_, modsInner) = makeCard()
        val modsHeaderRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        modsHeaderRow.addView(TextView(this).apply {
            text = getString(R.string.launcher_mods_title)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 16f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            setTextColor(onSurface)
        }, LinearLayout.LayoutParams(0, -2, 1f))
        modsBadge = makeBadge()
        modsHeaderRow.addView(modsBadge, LinearLayout.LayoutParams(-2, -2))
        modsInner.addView(modsHeaderRow, LinearLayout.LayoutParams(-1, -2).apply {
            bottomMargin = dp(8)
        })
        val modsBtnRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        modsBtnRow.addView(
            makeTonalButton(getString(R.string.launcher_btn_import_mods_zip), compact = true) {
                pickModsZips.launch(arrayOf("application/zip", "application/octet-stream", "*/*"))
            },
            LinearLayout.LayoutParams(0, -2, 1f).apply { marginEnd = dp(6) }
        )
        modsBtnRow.addView(
            makeTonalButton("DMA Song Packs", compact = true) {
                DmaStoreHelper.showDmaStoreDialog(this, LauncherPrefs.defaultModsDir(this)) {
                    if (!isFinishing && !isDestroyed) refreshStatus()
                }
            },
            LinearLayout.LayoutParams(0, -2, 1f)
        )
        modsInner.addView(modsBtnRow, LinearLayout.LayoutParams(-1, -2))

        // Hierarchical Mods Tree Container
        modsHierarchyContainer = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(0, dp(8), 0, 0)
        }
        modsInner.addView(modsHierarchyContainer, LinearLayout.LayoutParams(-1, -2))

        // ---- Compact Tools Row (replaces 3 tall stacked buttons!) ----
        val toolsRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        toolsRow.addView(makeTonalButton("3D Shaders", compact = true) {
            val cacheDir = java.io.File(LauncherPrefs.defaultModsDir(this), ".shader_cache")
            setBusy(true, "Compiling Future Tone 3D shaders on-device...")
            thread(name = "ShaderPrecompile") {
                val count = runCatching { GraphicsCheck.precompileShaders(cacheDir.absolutePath, GraphicsCheck.preferAngle(this)) }.getOrDefault(0)
                runOnUiThread {
                    setBusy(false)
                    val msg = if (count > 0) "Compiled and cached $count 3D shaders."
                        else "Shader precompilation unavailable on this driver."
                    Snackbar.make(rootView, msg, Snackbar.LENGTH_LONG).show()
                }
            }
        }, LinearLayout.LayoutParams(0, -2, 1f).apply { marginEnd = dp(6) })
        toolsRow.addView(makeTonalButton("ANGLE", compact = true) {
            Thread {
                val result = runCatching { GraphicsCheck.run(true) }.getOrElse { "Graphics check failed." }
                runOnUiThread {
                    if (!isFinishing && !isDestroyed)
                        androidx.appcompat.app.AlertDialog.Builder(this)
                            .setTitle("Graphics driver")
                            .setMessage("Bundled ANGLE test\n$result\n\nSelected: " +
                                if (GraphicsCheck.preferAngle(this)) "ANGLE with automatic fallback" else "System GLES")
                            .setPositiveButton("Use ANGLE") { _, _ -> GraphicsCheck.setAngle(this, true) }
                            .setNegativeButton("System GLES") { _, _ -> GraphicsCheck.setAngle(this, false) }
                            .setNeutralButton("Cancel", null)
                            .show()
                }
            }.start()
        }, LinearLayout.LayoutParams(0, -2, 0.75f).apply { marginEnd = dp(6) })
        toolsRow.addView(makeTonalButton("Update", compact = true) {
            DmaStoreHelper.checkGitHubUpdate(this, silentIfUpToDate = false)
        }, LinearLayout.LayoutParams(0, -2, 0.8f).apply { marginEnd = dp(6) })
        toolsRow.addView(makeTonalButton("Settings", compact = true) {
            showLauncherSettings()
        }, LinearLayout.LayoutParams(0, -2, 0.85f))
        container.addView(toolsRow, LinearLayout.LayoutParams(-1, -2).apply {
            bottomMargin = dp(8)
        })

        // ---- Compact Credits Caption ----
        container.addView(TextView(this).apply {
            text = getString(R.string.launcher_credits_body)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 11.5f)
            setTextColor(onSurfaceVariant)
            gravity = Gravity.CENTER_HORIZONTAL
            setPadding(dp(8), dp(2), dp(8), dp(4))
        })

        return root
    }

    private fun styleBadge(view: TextView, ok: Boolean, text: String) {
        view.text = text
        view.setTextColor(ContextCompat.getColor(this, if (ok) R.color.status_ok else R.color.status_warn))
        view.background = GradientDrawable().apply {
            cornerRadius = dp(12).toFloat()
            setColor(ContextCompat.getColor(this@LauncherActivity, if (ok) R.color.status_ok_bg else R.color.status_warn_bg))
        }
    }

    private fun updateDmaQueueBanner() {
        if (isFinishing || isDestroyed) return
        val snap = DmaStoreHelper.getQueueSnapshot()
        val active = snap.active
        if (active == null && snap.pendingCount == 0) {
            dmaQueueCard.visibility = View.GONE
            return
        }
        dmaQueueCard.visibility = View.VISIBLE
        dmaQueueClearBtn.visibility = if (snap.pendingCount > 0) View.VISIBLE else View.GONE
        val pendingSuffix = if (snap.pendingCount > 0) " • В очереди ещё: ${snap.pendingCount}" else ""
        dmaQueueTitle.text = "Очередь DMA$pendingSuffix"
        dmaQueueDetail.text = when (active?.state) {
            DmaQueueItemState.DOWNLOADING -> "Загрузка: ${active.pack.name} (${active.detail})"
            DmaQueueItemState.EXTRACTING -> "Распаковка: ${active.pack.name} (${active.detail})"
            else -> "Подготовка следующей загрузки..."
        }
        if (active?.state == DmaQueueItemState.DOWNLOADING && active.progress >= 0) {
            dmaQueueBar.isIndeterminate = false
            dmaQueueBar.setProgressCompat(active.progress, false)
        } else {
            dmaQueueBar.isIndeterminate = true
        }
    }

    private fun refreshStatus() {
        val assetsDir = LauncherPrefs.defaultAssetsDir(this)
        LauncherPrefs.setAssetsDir(this, assetsDir)
        val modsDir = LauncherPrefs.defaultModsDir(this)
        LauncherPrefs.setModsDir(this, modsDir)

        val assetsOk = LauncherPrefs.hasRequiredAssets(assetsDir)
        val modPacks = LauncherPrefs.scanInstalledMods(modsDir)
        val totalSongs = modPacks.sumOf { it.songs.size }

        // Hide the entire Assets setup card automatically once assets are loaded!
        assetsCard.visibility = if (assetsOk) View.GONE else View.VISIBLE
        styleBadge(
            assetsBadge,
            assetsOk,
            if (assetsOk) getString(R.string.launcher_assets_ready)
            else getString(R.string.launcher_assets_missing)
        )
        assetsPathText.text = assetsDir.absolutePath

        styleBadge(
            modsBadge,
            totalSongs > 0,
            if (modPacks.isNotEmpty())
                getString(R.string.launcher_mods_summary, modPacks.size, totalSongs)
            else
                getString(R.string.launcher_mods_empty)
        )

        rebuildModsHierarchy(modPacks)
        launchButton.alpha = if (assetsOk) 1.0f else 0.55f
    }

    private fun rebuildModsHierarchy(packs: List<ModPackInfo>) {
        modsHierarchyContainer.removeAllViews()
        if (packs.isEmpty()) return

        val onSurface = themeColor(com.google.android.material.R.attr.colorOnSurface, R.color.md_theme_onSurface)
        val onSurfaceVariant = themeColor(com.google.android.material.R.attr.colorOnSurfaceVariant, R.color.md_theme_onSurfaceVariant)
        val primaryColor = themeColor(com.google.android.material.R.attr.colorPrimary, R.color.md_theme_primary)
        val surfaceHighest = themeColor(com.google.android.material.R.attr.colorSurfaceContainerHigh, R.color.md_theme_surfaceVariant)
        val outlineVariant = themeColor(com.google.android.material.R.attr.colorOutlineVariant, R.color.md_theme_surfaceVariant)

        for (pack in packs) {
            val isExpanded = expandedMods.contains(pack.name)

            val packCard = LinearLayout(this).apply {
                orientation = LinearLayout.VERTICAL
                background = GradientDrawable().apply {
                    cornerRadius = dp(16).toFloat()
                    setColor(surfaceHighest)
                    setStroke(dp(1), outlineVariant)
                }
                setPadding(dp(14), dp(10), dp(14), dp(10))
            }

            // Mod pack header row: [▶/▼] [Mod Name + Song count] [✕ Delete]
            val headerRow = LinearLayout(this).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                isClickable = true
                setOnClickListener {
                    if (expandedMods.contains(pack.name)) expandedMods.remove(pack.name)
                    else expandedMods.add(pack.name)
                    rebuildModsHierarchy(packs)
                }
            }
            val arrow = TextView(this).apply {
                text = if (isExpanded) "▼" else "▶"
                setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
                setTextColor(primaryColor)
                setPadding(0, 0, dp(10), 0)
            }
            headerRow.addView(arrow)

            val titleCol = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }
            titleCol.addView(TextView(this).apply {
                text = pack.name
                setTextSize(TypedValue.COMPLEX_UNIT_SP, 15f)
                typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
                setTextColor(onSurface)
            })
            titleCol.addView(TextView(this).apply {
                text = getString(R.string.launcher_mod_song_count, pack.songs.size)
                setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
                setTextColor(onSurfaceVariant)
            })
            headerRow.addView(titleCol, LinearLayout.LayoutParams(0, -2, 1f))

            if (pack.dir != LauncherPrefs.defaultModsDir(this)) {
                val delBtn = TextView(this).apply {
                    text = "✕"
                    setTextSize(TypedValue.COMPLEX_UNIT_SP, 15f)
                    setTextColor(onSurfaceVariant)
                    setPadding(dp(12), dp(6), dp(6), dp(6))
                    setOnClickListener { confirmDeleteMod(pack) }
                }
                headerRow.addView(delBtn)
            }
            packCard.addView(headerRow, LinearLayout.LayoutParams(-1, -2))

            // Expanded songs & difficulties hierarchy
            if (isExpanded) {
                val divider = View(this).apply { setBackgroundColor(outlineVariant) }
                packCard.addView(divider, LinearLayout.LayoutParams(-1, dp(1)).apply {
                    topMargin = dp(8)
                    bottomMargin = dp(6)
                })
                if (pack.songs.isEmpty()) {
                    packCard.addView(TextView(this).apply {
                        text = getString(R.string.launcher_mod_no_songs)
                        setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f)
                        setTextColor(onSurfaceVariant)
                        setPadding(dp(18), dp(2), 0, dp(4))
                    })
                } else {
                    for (song in pack.songs) {
                        val songRow = LinearLayout(this).apply {
                            orientation = LinearLayout.VERTICAL
                            setPadding(dp(16), dp(5), dp(4), dp(5))
                        }
                        songRow.addView(TextView(this).apply {
                            text = "• ${song.title}"
                            setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f)
                            typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
                            setTextColor(onSurface)
                        })
                        if (song.difficulties.isNotEmpty()) {
                            songRow.addView(TextView(this).apply {
                                text = song.difficulties.joinToString("  •  ")
                                setTextSize(TypedValue.COMPLEX_UNIT_SP, 11.5f)
                                setTextColor(primaryColor)
                                setPadding(dp(10), dp(2), 0, 0)
                            })
                        }
                        packCard.addView(songRow, LinearLayout.LayoutParams(-1, -2))
                    }
                }
            }

            modsHierarchyContainer.addView(packCard, LinearLayout.LayoutParams(-1, -2).apply {
                bottomMargin = dp(10)
            })
        }
    }

    private fun confirmDeleteMod(pack: ModPackInfo) {
        if (busy) return
        AlertDialog.Builder(this)
            .setTitle(pack.name)
            .setMessage(getString(R.string.launcher_mod_delete_confirm, pack.name))
            .setPositiveButton(android.R.string.ok) { _, _ ->
                pack.dir.deleteRecursively()
                expandedMods.remove(pack.name)
                refreshStatus()
            }
            .setNegativeButton(android.R.string.cancel, null)
            .show()
    }

    private fun setBusy(working: Boolean, message: String = "") {
        busy = working
        progressBar.visibility = if (working) View.VISIBLE else View.GONE
        progressText.visibility = if (working) View.VISIBLE else View.GONE
        progressText.text = message
        for (btn in interactiveButtons) btn.isEnabled = !working
    }

    private fun importAssetsZip(uri: Uri) {
        val target = LauncherPrefs.defaultAssetsDir(this)
        setBusy(true, getString(R.string.launcher_working_extract, 0))
        thread(name = "AssetsZipImport") {
            try {
                val count = LauncherPrefs.extractAssetsZip(this, uri, target) { done ->
                    runOnUiThread { progressText.text = getString(R.string.launcher_working_extract, done) }
                }
                LauncherPrefs.setAssetsDir(this, target)
                runOnUiThread {
                    setBusy(false)
                    refreshStatus()
                    Snackbar.make(rootView, getString(R.string.launcher_import_done, count), Snackbar.LENGTH_LONG).show()
                }
            } catch (e: Exception) {
                runOnUiThread {
                    setBusy(false)
                    refreshStatus()
                    Snackbar.make(rootView, getString(R.string.launcher_import_failed, e.message ?: "?"), Snackbar.LENGTH_LONG).show()
                }
            }
        }
    }

    private fun importModZips(uris: List<Uri>) {
        val modsRoot = LauncherPrefs.defaultModsDir(this)
        setBusy(true, getString(R.string.launcher_working_mods_multi, 1, uris.size, 0))
        thread(name = "ModsMultiZipImport") {
            try {
                var totalFiles = 0
                val installedNames = mutableListOf<String>()
                uris.forEachIndexed { idx, uri ->
                    val (modName, count) = LauncherPrefs.extractModZip(this, uri, modsRoot) { done ->
                        runOnUiThread {
                            progressText.text = getString(
                                R.string.launcher_working_mods_multi, idx + 1, uris.size, done
                            )
                        }
                    }
                    totalFiles += count
                    installedNames.add(modName)
                }
                LauncherPrefs.setModsDir(this, modsRoot)
                runOnUiThread {
                    installedNames.forEach { expandedMods.add(it) }
                    setBusy(false)
                    refreshStatus()
                    Snackbar.make(
                        rootView,
                        getString(R.string.launcher_mods_import_done, uris.size, totalFiles),
                        Snackbar.LENGTH_LONG
                    ).show()
                }
            } catch (e: Exception) {
                runOnUiThread {
                    setBusy(false)
                    refreshStatus()
                    Snackbar.make(rootView, getString(R.string.launcher_import_failed, e.message ?: "?"), Snackbar.LENGTH_LONG).show()
                }
            }
        }
    }

    private fun showLauncherSettings() {
        val prefs = getSharedPreferences("project_diva_ft_launcher", MODE_PRIVATE)
        val modes = arrayOf("Fit (16:9)", "Fill proportionally", "Stretch to screen")
        androidx.appcompat.app.AlertDialog.Builder(this)
            .setTitle("2D video scaling")
            .setSingleChoiceItems(modes, prefs.getInt("video_scale", 1)) { dialog, selected ->
                prefs.edit().putInt("video_scale", selected).apply()
                dialog.dismiss()
            }
            .setPositiveButton("Assets ZIP") { _, _ ->
                if (!busy) pickAssetsZip.launch(arrayOf("application/zip", "application/octet-stream", "*/*"))
            }
            .setNegativeButton("Cancel", null)
            .show()
    }

    private fun onLaunchClicked() {
        val assetsDir = LauncherPrefs.defaultAssetsDir(this)
        if (!LauncherPrefs.hasRequiredAssets(assetsDir)) {
            Snackbar.make(rootView, getString(R.string.launcher_need_assets_toast), Snackbar.LENGTH_LONG).show()
            return
        }
        val modsDir = LauncherPrefs.defaultModsDir(this)
        startActivity(Intent(this, MainActivity::class.java).apply {
            putExtra(MainActivity.EXTRA_ASSETS_DIR, assetsDir.absolutePath)
            putExtra(MainActivity.EXTRA_MODS_DIR, modsDir.absolutePath)
        })
    }
}
