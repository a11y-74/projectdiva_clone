package org.comfy.port

import android.content.Intent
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
import java.io.File
import kotlin.concurrent.thread

/**
 * Material You (Material 3) launcher for Project Diva FT.
 * Lets the user supply their own SEGA assets (ZIP or folder) and Mods folder
 * so no copyrighted SEGA files are distributed inside the APK.
 */
class LauncherActivity : AppCompatActivity() {

    private lateinit var rootView: View
    private lateinit var assetsBadge: TextView
    private lateinit var assetsPathText: TextView
    private lateinit var modsBadge: TextView
    private lateinit var modsPathText: TextView
    private lateinit var progressBar: LinearProgressIndicator
    private lateinit var progressText: TextView
    private lateinit var launchButton: MaterialButton
    private val interactiveButtons = mutableListOf<MaterialButton>()

    @Volatile
    private var busy = false

    private val pickAssetsZip = registerForActivityResult(
        ActivityResultContracts.OpenDocument()
    ) { uri -> if (uri != null) importAssetsZip(uri) }

    private val pickAssetsFolder = registerForActivityResult(
        ActivityResultContracts.OpenDocumentTree()
    ) { uri -> if (uri != null) selectAssetsFolder(uri) }

    private val pickModsFolder = registerForActivityResult(
        ActivityResultContracts.OpenDocumentTree()
    ) { uri -> if (uri != null) selectModsFolder(uri) }

    private val pickModsZip = registerForActivityResult(
        ActivityResultContracts.OpenDocument()
    ) { uri -> if (uri != null) importModsZip(uri) }

    override fun onCreate(savedInstanceState: Bundle?) {
        DynamicColors.applyToActivityIfAvailable(this)
        super.onCreate(savedInstanceState)
        WindowCompat.setDecorFitsSystemWindows(window, false)
        setContentView(buildUi())
        refreshStatus()
    }

    override fun onResume() {
        super.onResume()
        if (!busy) refreshStatus()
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

        val scroll = NestedScrollView(this).apply {
            setBackgroundColor(surfaceBg)
            isFillViewport = true
        }
        rootView = scroll

        val container = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(20), dp(24), dp(20), dp(32))
        }
        scroll.addView(container, LinearLayout.LayoutParams(-1, -2))

        ViewCompat.setOnApplyWindowInsetsListener(scroll) { _, insets ->
            val bars = insets.getInsets(WindowInsetsCompat.Type.systemBars())
            container.setPadding(
                dp(20) + bars.left,
                dp(20) + bars.top,
                dp(20) + bars.right,
                dp(28) + bars.bottom
            )
            insets
        }

        // ---- Header with App Icon + Title ----
        val header = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(dp(4), dp(8), dp(4), dp(20))
        }
        val icon = ImageView(this).apply {
            setImageResource(R.mipmap.ic_launcher)
            scaleType = ImageView.ScaleType.CENTER_CROP
        }
        header.addView(icon, LinearLayout.LayoutParams(dp(64), dp(64)).apply {
            marginEnd = dp(16)
        })
        val titleStack = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }
        titleStack.addView(TextView(this).apply {
            text = getString(R.string.app_name)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 26f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            setTextColor(onSurface)
        })
        titleStack.addView(TextView(this).apply {
            text = getString(R.string.launcher_subtitle)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 14f)
            setTextColor(onSurfaceVariant)
        })
        header.addView(titleStack)
        container.addView(header)

        // ---- Progress Bar (shown during ZIP extract / folder copy) ----
        progressBar = LinearProgressIndicator(this).apply {
            isIndeterminate = true
            visibility = View.GONE
            trackCornerRadius = dp(6)
        }
        progressText = TextView(this).apply {
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 13f)
            setTextColor(onSurfaceVariant)
            setPadding(dp(4), dp(6), dp(4), dp(14))
            visibility = View.GONE
        }
        container.addView(progressBar, LinearLayout.LayoutParams(-1, -2))
        container.addView(progressText, LinearLayout.LayoutParams(-1, -2))

        fun makeCard(): Pair<MaterialCardView, LinearLayout> {
            val card = MaterialCardView(this).apply {
                radius = dp(24).toFloat()
                cardElevation = 0f
                setCardBackgroundColor(surfaceContainer)
                strokeWidth = dp(1)
                strokeColor = outlineVariant
                useCompatPadding = false
            }
            val inner = LinearLayout(this).apply {
                orientation = LinearLayout.VERTICAL
                setPadding(dp(20), dp(18), dp(20), dp(18))
            }
            card.addView(inner, LinearLayout.LayoutParams(-1, -2))
            container.addView(card, LinearLayout.LayoutParams(-1, -2).apply {
                bottomMargin = dp(14)
            })
            return card to inner
        }

        fun makeBadge(): TextView = TextView(this).apply {
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            setPadding(dp(12), dp(5), dp(12), dp(5))
        }

        val secondaryContainer = themeColor(
            com.google.android.material.R.attr.colorSecondaryContainer,
            R.color.md_theme_secondaryContainer
        )
        val onSecondaryContainer = themeColor(
            com.google.android.material.R.attr.colorOnSecondaryContainer,
            R.color.md_theme_onSecondaryContainer
        )

        fun makeActionButton(label: String, tonal: Boolean, onClick: () -> Unit): MaterialButton {
            val styleAttr = if (tonal)
                com.google.android.material.R.attr.materialButtonStyle
            else
                com.google.android.material.R.attr.materialButtonOutlinedStyle
            return MaterialButton(this, null, styleAttr).apply {
                text = label
                cornerRadius = dp(20)
                isAllCaps = false
                if (tonal) {
                    backgroundTintList = android.content.res.ColorStateList.valueOf(secondaryContainer)
                    setTextColor(onSecondaryContainer)
                }
                setOnClickListener { if (!busy) onClick() }
                interactiveButtons.add(this)
            }
        }

        // ---- Card 1: Game Assets (SEGA assets external import) ----
        val (_, assetsInner) = makeCard()
        assetsInner.addView(TextView(this).apply {
            text = getString(R.string.launcher_assets_title)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 18f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            setTextColor(onSurface)
        })
        assetsBadge = makeBadge()
        assetsInner.addView(assetsBadge, LinearLayout.LayoutParams(-2, -2).apply {
            topMargin = dp(8)
            bottomMargin = dp(8)
        })
        assetsInner.addView(TextView(this).apply {
            text = getString(R.string.launcher_assets_desc)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f)
            setTextColor(onSurfaceVariant)
            setLineSpacing(dp(2).toFloat(), 1.0f)
        })
        assetsPathText = TextView(this).apply {
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
            setTextColor(onSurfaceVariant)
            setPadding(0, dp(8), 0, dp(12))
        }
        assetsInner.addView(assetsPathText)

        val assetsBtnRow = LinearLayout(this).apply { orientation = LinearLayout.HORIZONTAL }
        assetsBtnRow.addView(
            makeActionButton(getString(R.string.launcher_btn_import_assets_zip), true) {
                pickAssetsZip.launch(arrayOf("application/zip", "application/octet-stream", "*/*"))
            },
            LinearLayout.LayoutParams(0, -2, 1f).apply { marginEnd = dp(8) }
        )
        assetsBtnRow.addView(
            makeActionButton(getString(R.string.launcher_btn_select_assets_folder), false) {
                pickAssetsFolder.launch(null)
            },
            LinearLayout.LayoutParams(0, -2, 1f)
        )
        assetsInner.addView(assetsBtnRow, LinearLayout.LayoutParams(-1, -2))

        // ---- Card 2: Mods & Song Packs ----
        val (_, modsInner) = makeCard()
        modsInner.addView(TextView(this).apply {
            text = getString(R.string.launcher_mods_title)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 18f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            setTextColor(onSurface)
        })
        modsBadge = makeBadge()
        modsInner.addView(modsBadge, LinearLayout.LayoutParams(-2, -2).apply {
            topMargin = dp(8)
            bottomMargin = dp(8)
        })
        modsInner.addView(TextView(this).apply {
            text = getString(R.string.launcher_mods_desc)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f)
            setTextColor(onSurfaceVariant)
            setLineSpacing(dp(2).toFloat(), 1.0f)
        })
        modsPathText = TextView(this).apply {
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
            setTextColor(onSurfaceVariant)
            setPadding(0, dp(8), 0, dp(12))
        }
        modsInner.addView(modsPathText)

        val modsBtnRow = LinearLayout(this).apply { orientation = LinearLayout.HORIZONTAL }
        modsBtnRow.addView(
            makeActionButton(getString(R.string.launcher_btn_select_mods_folder), true) {
                pickModsFolder.launch(null)
            },
            LinearLayout.LayoutParams(0, -2, 1f).apply { marginEnd = dp(8) }
        )
        modsBtnRow.addView(
            makeActionButton(getString(R.string.launcher_btn_import_mods_zip), false) {
                pickModsZip.launch(arrayOf("application/zip", "application/octet-stream", "*/*"))
            },
            LinearLayout.LayoutParams(0, -2, 1f)
        )
        modsInner.addView(modsBtnRow, LinearLayout.LayoutParams(-1, -2))

        // ---- Primary CTA: Launch Project Diva FT ----
        launchButton = MaterialButton(this).apply {
            text = getString(R.string.launcher_btn_launch)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 16f)
            cornerRadius = dp(28)
            isAllCaps = false
            minimumHeight = dp(56)
            setOnClickListener { onLaunchClicked() }
            interactiveButtons.add(this)
        }
        container.addView(launchButton, LinearLayout.LayoutParams(-1, dp(56)).apply {
            topMargin = dp(4)
            bottomMargin = dp(18)
        })

        // ---- Card 3: Credits ----
        val (_, creditsInner) = makeCard()
        creditsInner.addView(TextView(this).apply {
            text = getString(R.string.launcher_credits_title)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 17f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            setTextColor(onSurface)
            setPadding(0, 0, 0, dp(8))
        })
        creditsInner.addView(TextView(this).apply {
            text = getString(R.string.launcher_credits_body)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f)
            setTextColor(onSurfaceVariant)
            setLineSpacing(dp(3).toFloat(), 1.0f)
        })

        return scroll
    }

    private fun styleBadge(view: TextView, ok: Boolean, text: String) {
        view.text = text
        view.setTextColor(ContextCompat.getColor(this, if (ok) R.color.status_ok else R.color.status_warn))
        view.background = GradientDrawable().apply {
            cornerRadius = dp(12).toFloat()
            setColor(ContextCompat.getColor(this@LauncherActivity, if (ok) R.color.status_ok_bg else R.color.status_warn_bg))
        }
    }

    private fun refreshStatus() {
        val assetsDir = LauncherPrefs.getAssetsDir(this)
        val modsDir = LauncherPrefs.getModsDir(this)
        val assetsOk = LauncherPrefs.hasRequiredAssets(assetsDir)
        val modCount = LauncherPrefs.countModPacksOrCharts(modsDir)

        styleBadge(
            assetsBadge,
            assetsOk,
            if (assetsOk) getString(R.string.launcher_assets_ready)
            else getString(R.string.launcher_assets_missing)
        )
        assetsPathText.text = assetsDir.absolutePath

        styleBadge(
            modsBadge,
            modCount > 0,
            if (modCount > 0) getString(R.string.launcher_mods_ready, modCount)
            else getString(R.string.launcher_mods_empty)
        )
        modsPathText.text = modsDir.absolutePath

        launchButton.alpha = if (assetsOk) 1.0f else 0.55f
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
                val count = LauncherPrefs.extractZip(this, uri, target) { done ->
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

    private fun selectAssetsFolder(treeUri: Uri) {
        try {
            contentResolver.takePersistableUriPermission(treeUri, Intent.FLAG_GRANT_READ_URI_PERMISSION)
        } catch (_: Exception) {}

        // Fast path: if the folder resolves directly to readable storage and has dev_rom, use it in-place!
        val direct = LauncherPrefs.tryResolveDirectDirectory(treeUri)
        if (direct != null) {
            val candidate = if (direct.name.equals("dev_rom", true)) direct.parentFile ?: direct else direct
            if (LauncherPrefs.hasRequiredAssets(candidate)) {
                LauncherPrefs.setAssetsDir(this, candidate)
                refreshStatus()
                Snackbar.make(rootView, getString(R.string.launcher_assets_ready), Snackbar.LENGTH_SHORT).show()
                return
            }
        }

        // Reliable SAF copy path into app external storage so C++ always has full fast file access.
        val target = LauncherPrefs.defaultAssetsDir(this)
        setBusy(true, getString(R.string.launcher_working_copy, 0))
        thread(name = "AssetsFolderImport") {
            try {
                val count = LauncherPrefs.copyDocumentTree(this, treeUri, target, true) { done ->
                    runOnUiThread { progressText.text = getString(R.string.launcher_working_copy, done) }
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

    private fun selectModsFolder(treeUri: Uri) {
        try {
            contentResolver.takePersistableUriPermission(treeUri, Intent.FLAG_GRANT_READ_URI_PERMISSION)
        } catch (_: Exception) {}

        val direct = LauncherPrefs.tryResolveDirectDirectory(treeUri)
        if (direct != null && LauncherPrefs.countModPacksOrCharts(direct) > 0) {
            LauncherPrefs.setModsDir(this, direct)
            refreshStatus()
            Snackbar.make(
                rootView,
                getString(R.string.launcher_mods_ready, LauncherPrefs.countModPacksOrCharts(direct)),
                Snackbar.LENGTH_SHORT
            ).show()
            return
        }

        val target = LauncherPrefs.defaultModsDir(this)
        setBusy(true, getString(R.string.launcher_working_copy, 0))
        thread(name = "ModsFolderImport") {
            try {
                val count = LauncherPrefs.copyDocumentTree(this, treeUri, target, false) { done ->
                    runOnUiThread { progressText.text = getString(R.string.launcher_working_copy, done) }
                }
                LauncherPrefs.setModsDir(this, target)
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

    private fun importModsZip(uri: Uri) {
        val target = LauncherPrefs.defaultModsDir(this)
        setBusy(true, getString(R.string.launcher_working_extract, 0))
        thread(name = "ModsZipImport") {
            try {
                val count = LauncherPrefs.extractZip(this, uri, target) { done ->
                    runOnUiThread { progressText.text = getString(R.string.launcher_working_extract, done) }
                }
                LauncherPrefs.setModsDir(this, target)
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

    private fun onLaunchClicked() {
        val assetsDir = LauncherPrefs.getAssetsDir(this)
        if (!LauncherPrefs.hasRequiredAssets(assetsDir)) {
            Snackbar.make(rootView, getString(R.string.launcher_need_assets_toast), Snackbar.LENGTH_LONG).show()
            return
        }
        val modsDir = LauncherPrefs.getModsDir(this)
        startActivity(Intent(this, MainActivity::class.java).apply {
            putExtra(MainActivity.EXTRA_ASSETS_DIR, assetsDir.absolutePath)
            putExtra(MainActivity.EXTRA_MODS_DIR, modsDir.absolutePath)
        })
    }
}
