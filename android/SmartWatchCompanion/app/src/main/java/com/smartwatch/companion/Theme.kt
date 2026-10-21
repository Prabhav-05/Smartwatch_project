package com.smartwatch.companion

import android.app.Activity
import android.os.Build
import androidx.compose.material3.*
import androidx.compose.runtime.Composable
import androidx.compose.runtime.SideEffect
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalView
import androidx.core.view.WindowCompat
import androidx.compose.ui.text.font.Font
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.unit.sp

// =============================================================================
// Monochrome Dark Theme — Black + Emerald Green accents
// =============================================================================

// ---- Primary accent (emerald green) -----------------------------------------
val AccentGreen = Color(0xFF10B981)
val AccentGreenDim = Color(0xFF064E3B)
val AccentGreenSubtle = Color(0xFF0D3D2E)

// ---- Info / secondary accent (blue) -----------------------------------------
val AccentBlue = Color(0xFF3B82F6)
val AccentBlueDim = Color(0xFF1E3A5F)

// ---- Backgrounds (pure black → grays) ---------------------------------------
val Bg0 = Color(0xFF000000)
val Bg1 = Color(0xFF0A0A0A)
val BgCard = Color(0xFF111111)
val Bg2 = Color(0xFF1A1A1A)
val Bg3 = Color(0xFF222222)

// ---- Text -------------------------------------------------------------------
val TextPrimary = Color(0xFFF5F5F5)
val TextSecondary = Color(0xFF999999)
val TextTertiary = Color(0xFF555555)

// ---- Status -----------------------------------------------------------------
val StatusConnected = Color(0xFF10B981)
val StatusDisconnected = Color(0xFFEF4444)
val StatusScanning = Color(0xFFF59E0B)
val StatusInfo = Color(0xFF3B82F6)
val StatusWarning = Color(0xFFF59E0B)
val StatusError = Color(0xFFEF4444)

// ---- Borders / dividers -----------------------------------------------------
val CardBorder = Color(0xFF1F1F1F)
val DividerColor = Color(0xFF1A1A1A)

private val DarkColorScheme = darkColorScheme(
    primary = AccentGreen,
    onPrimary = Color.White,
    primaryContainer = AccentGreenDim,
    onPrimaryContainer = AccentGreen,

    secondary = AccentBlue,
    onSecondary = Color.White,
    secondaryContainer = AccentBlueDim,
    onSecondaryContainer = AccentBlue,

    tertiary = StatusWarning,
    onTertiary = Color(0xFF2F1E00),
    tertiaryContainer = Color(0xFF332200),
    onTertiaryContainer = StatusWarning,

    background = Bg0,
    onBackground = TextPrimary,

    surface = BgCard,
    onSurface = TextPrimary,
    surfaceVariant = Bg2,
    onSurfaceVariant = TextSecondary,
    surfaceTint = Color.Transparent,

    error = StatusError,
    onError = Color.White,
    errorContainer = Color(0xFF3B1111),
    onErrorContainer = Color(0xFFFFB4B4),

    outline = CardBorder,
    outlineVariant = DividerColor,

    inverseSurface = Color(0xFFE5E5E5),
    inverseOnSurface = Color(0xFF1A1A1A),
    inversePrimary = AccentGreenDim,

    scrim = Color(0xCC000000)
)

@Composable
fun SmartWatchTheme(
    darkTheme: Boolean = true,
    content: @Composable () -> Unit
) {
    val colorScheme = DarkColorScheme

    val view = LocalView.current
    if (!view.isInEditMode) {
        SideEffect {
            val window = (view.context as Activity).window
            window.statusBarColor = colorScheme.background.toArgb()
            window.navigationBarColor = colorScheme.background.toArgb()
            WindowCompat.getInsetsController(window, view).isAppearanceLightStatusBars = false
            WindowCompat.getInsetsController(window, view).isAppearanceLightNavigationBars = false
        }
    }

    MaterialTheme(
        colorScheme = colorScheme,
        typography = Typography(),
        content = content
    )
}
