package org.vita3k.emulator.ui.theme

import android.app.Activity
import android.os.Build
import androidx.compose.material3.*
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.SideEffect
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.window.DialogWindowProvider
import androidx.core.view.WindowInsetsControllerCompat

// RubyParty fork: deep wine background with gold accents and cream text, after the RubyParty icon
private val AppBackgroundColor = Color(0xFF1F0D14)
private val AppTopBarColor = Color(0xFF2E1220)

private val AppColorScheme = darkColorScheme(
    primary = Color(0xFFE2B65C),
    onPrimary = Color(0xFF2A1606),
    primaryContainer = Color(0xFF5A2236),
    onPrimaryContainer = Color(0xFFFFE3B0),
    secondary = Color(0xFFC9A7A0),
    onSecondary = Color(0xFF2A1018),
    secondaryContainer = Color(0xFF43202E),
    onSecondaryContainer = Color(0xFFF2DED6),
    tertiary = Color(0xFFD8BFB4),
    onTertiary = Color(0xFF2A1018),
    background = AppBackgroundColor,
    onBackground = Color(0xFFF5E9DC),
    surface = AppTopBarColor,
    onSurface = Color(0xFFF5E9DC),
    surfaceVariant = Color(0xFF3A1A29),
    onSurfaceVariant = Color(0xFFCDB6A8),
    surfaceContainerHigh = Color(0xFF351725),
    surfaceContainerHighest = Color(0xFF3F1D2D),
    outline = Color(0xFF6A3B4D),
    error = Color(0xFFFF8A80),
    onError = Color(0xFF2A0000)
)
)

@Composable
@Suppress("DEPRECATION")
fun Vita3KTheme(
    content: @Composable () -> Unit
) {
    val view = LocalView.current
    if (!view.isInEditMode) {
        val transparentSystemBar = Color.Transparent.toArgb()
        SideEffect {
            val window = (view.context as? Activity)?.window ?: return@SideEffect
            window.statusBarColor = transparentSystemBar
            window.navigationBarColor = transparentSystemBar
            WindowInsetsControllerCompat(window, view).apply {
                isAppearanceLightStatusBars = false
                isAppearanceLightNavigationBars = false
            }
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                window.isStatusBarContrastEnforced = false
                window.isNavigationBarContrastEnforced = false
            }
        }
    }

    MaterialTheme(
        colorScheme = AppColorScheme,
        content = content
    )
}

/**
 * A fraction in [0, 1] that is used uniformly for all modal scrim / dialog dim effects.
 * Apply it to:
 *   - ModalBottomSheet via `scrimColor = Color.Black.copy(alpha = SCRIM_ALPHA)`
 *   - Dialog / AlertDialog via [ApplyDialogDim]
 */
const val SCRIM_ALPHA = 0.4f

/**
 * Must be called inside a Dialog or AlertDialog composable scope to reduce the system dim amount
 * to the app-wide [SCRIM_ALPHA] value. Place it at the beginning of the dialog's content lambda.
 */
@Composable
fun ApplyDialogDim() {
    val view = LocalView.current
    if (!view.isInEditMode) {
        // Check both the view itself and its parent — Compose's Dialog sets DialogWindowProvider
        // on the DialogLayout (the direct parent of the composable view tree), but the exact
        // position in the hierarchy can vary by API level and Material3 version.
        DisposableEffect(Unit) {
            val provider = (view as? DialogWindowProvider)
                ?: (view.parent as? DialogWindowProvider)
            provider?.window?.setDimAmount(SCRIM_ALPHA)
            onDispose {}
        }
    }
}
