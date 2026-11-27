package com.smartwatch.companion

import android.app.Activity
import android.os.Build
import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.*
import androidx.compose.runtime.Composable
import androidx.compose.runtime.SideEffect
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.core.view.WindowCompat

private val LightPalette = lightColorScheme(
    primary = Color(0xFF216142), onPrimary = Color.White,
    primaryContainer = Color(0xFFD8EDCD), onPrimaryContainer = Color(0xFF173C25),
    secondary = Color(0xFF4D60A4), onSecondary = Color.White,
    secondaryContainer = Color(0xFFE0E5FF), onSecondaryContainer = Color(0xFF23356F),
    tertiary = Color(0xFF805119), onTertiary = Color.White,
    tertiaryContainer = Color(0xFFFFDDB1), onTertiaryContainer = Color(0xFF492A03),
    background = Color(0xFFF6F7F0), onBackground = Color(0xFF18221B),
    surface = Color.White, onSurface = Color(0xFF18221B),
    surfaceVariant = Color(0xFFE8EDE3), onSurfaceVariant = Color(0xFF4C5D50),
    outline = Color(0xFF738175), outlineVariant = Color(0xFFD4DDD0),
    error = Color(0xFFB3261E), onError = Color.White,
    errorContainer = Color(0xFFFFDAD6), onErrorContainer = Color(0xFF410002),
    surfaceTint = Color(0xFF216142)
)
private val DarkPalette = darkColorScheme(
    primary = Color(0xFFB9E6A8), onPrimary = Color(0xFF183B20),
    primaryContainer = Color(0xFF284B34), onPrimaryContainer = Color(0xFFD8EDCD),
    secondary = Color(0xFFBDC9FF), onSecondary = Color(0xFF24346F),
    secondaryContainer = Color(0xFF34457C), onSecondaryContainer = Color(0xFFE0E5FF),
    tertiary = Color(0xFFEEBF87), onTertiary = Color(0xFF482A06),
    tertiaryContainer = Color(0xFF634019), onTertiaryContainer = Color(0xFFFFDDB1),
    background = Color(0xFF101713), onBackground = Color(0xFFE6EDE3),
    surface = Color(0xFF19231D), onSurface = Color(0xFFE6EDE3),
    surfaceVariant = Color(0xFF29362D), onSurfaceVariant = Color(0xFFBBC8BA),
    outline = Color(0xFF8B9A8A), outlineVariant = Color(0xFF3B4B3E),
    error = Color(0xFFFFB4AB), onError = Color(0xFF690005),
    errorContainer = Color(0xFF5C1915), onErrorContainer = Color(0xFFFFDAD6),
    surfaceTint = Color(0xFFB9E6A8)
)

enum class AppAccent(val title: String, val light: Color, val dark: Color, val pale: Color, val deep: Color) {
    FOREST("Forest", Color(0xFF216142), Color(0xFFB9E6A8), Color(0xFFD8EDCD), Color(0xFF284B34)),
    OCEAN("Ocean", Color(0xFF245EA0), Color(0xFFA8CDFF), Color(0xFFD6E5FF), Color(0xFF22466F)),
    LAVENDER("Lavender", Color(0xFF6945A0), Color(0xFFD5BAFF), Color(0xFFEBDcff), Color(0xFF503373)),
    ROSE("Rose", Color(0xFF983D62), Color(0xFFFFB1CD), Color(0xFFFFD9E5), Color(0xFF71304C)),
    AMBER("Amber", Color(0xFF805519), Color(0xFFF2C078), Color(0xFFFFDFB0), Color(0xFF60431E)),
    TEAL("Teal", Color(0xFF006A67), Color(0xFF85D6D0), Color(0xFFB4EFEB), Color(0xFF004F4C))
}

internal fun appColorScheme(dark: Boolean, accent: AppAccent): ColorScheme {
    val base = if (dark) DarkPalette else LightPalette
    if (accent == AppAccent.FOREST) return base
    return base.copy(primary = if (dark) accent.dark else accent.light,
        onPrimary = if (dark) Color(0xFF101713) else Color.White,
        primaryContainer = if (dark) accent.deep else accent.pale,
        onPrimaryContainer = if (dark) accent.pale else Color(0xFF18221B),
        surfaceTint = if (dark) accent.dark else accent.light)
}

// Semantic aliases keep every existing control theme-aware while preserving
// its data source, persistence key and watch callback.
val AccentGreen: Color @Composable get() = MaterialTheme.colorScheme.primary
val OnAccent: Color @Composable get() = MaterialTheme.colorScheme.onPrimary
val AccentGreenDim: Color @Composable get() = MaterialTheme.colorScheme.primaryContainer
val AccentGreenSubtle: Color @Composable get() = MaterialTheme.colorScheme.primaryContainer
val AccentBlue: Color @Composable get() = MaterialTheme.colorScheme.secondary
val AccentBlueDim: Color @Composable get() = MaterialTheme.colorScheme.secondaryContainer
val Bg0: Color @Composable get() = MaterialTheme.colorScheme.background
val Bg1: Color @Composable get() = MaterialTheme.colorScheme.background
val BgCard: Color @Composable get() = MaterialTheme.colorScheme.surface
val Bg2: Color @Composable get() = MaterialTheme.colorScheme.surfaceVariant
val Bg3: Color @Composable get() = MaterialTheme.colorScheme.surfaceVariant
val TextPrimary: Color @Composable get() = MaterialTheme.colorScheme.onSurface
val TextSecondary: Color @Composable get() = MaterialTheme.colorScheme.onSurfaceVariant
val TextTertiary: Color @Composable get() = MaterialTheme.colorScheme.onSurfaceVariant
val StatusConnected: Color @Composable get() = MaterialTheme.colorScheme.primary
val StatusDisconnected: Color @Composable get() = MaterialTheme.colorScheme.error
val StatusScanning: Color @Composable get() = MaterialTheme.colorScheme.tertiary
val StatusInfo: Color @Composable get() = MaterialTheme.colorScheme.secondary
val StatusWarning: Color @Composable get() = MaterialTheme.colorScheme.tertiary
val StatusError: Color @Composable get() = MaterialTheme.colorScheme.error
val CardBorder: Color @Composable get() = MaterialTheme.colorScheme.outline
val DividerColor: Color @Composable get() = MaterialTheme.colorScheme.outlineVariant

private fun type(size: Int, line: Int, weight: FontWeight = FontWeight.Normal, tracking: Float = 0f) =
    TextStyle(fontFamily = FontFamily.SansSerif, fontWeight = weight, fontSize = size.sp,
        lineHeight = line.sp, letterSpacing = tracking.sp)

private val AppTypography = Typography(
    displayLarge = type(56, 64, FontWeight.SemiBold, -2f),
    displayMedium = type(44, 52, FontWeight.SemiBold, -1.5f),
    headlineLarge = type(32, 40, FontWeight.SemiBold, -0.8f),
    headlineMedium = type(28, 36, FontWeight.SemiBold, -0.5f),
    headlineSmall = type(24, 32, FontWeight.Medium, -0.3f),
    titleLarge = type(22, 28, FontWeight.Medium),
    titleMedium = type(16, 24, FontWeight.SemiBold),
    titleSmall = type(14, 20, FontWeight.SemiBold),
    bodyLarge = type(16, 24),
    bodyMedium = type(14, 22),
    bodySmall = type(12, 18),
    labelLarge = type(14, 20, FontWeight.SemiBold),
    labelMedium = type(12, 16, FontWeight.Medium)
)

@Composable
fun SmartWatchTheme(
    darkTheme: Boolean = isSystemInDarkTheme(),
    useDynamicColor: Boolean = false,
    accent: AppAccent = AppAccent.FOREST,
    content: @Composable () -> Unit
) {
    val context = LocalContext.current
    val colors = if (useDynamicColor && Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
        if (darkTheme) dynamicDarkColorScheme(context) else dynamicLightColorScheme(context)
    } else appColorScheme(darkTheme, accent)
    val view = LocalView.current
    if (!view.isInEditMode) SideEffect {
        val window = (view.context as? Activity)?.window ?: return@SideEffect
        WindowCompat.setDecorFitsSystemWindows(window, false)
        window.statusBarColor = colors.background.toArgb()
        window.navigationBarColor = colors.surface.toArgb()
        WindowCompat.getInsetsController(window, view).apply {
            isAppearanceLightStatusBars = !darkTheme
            isAppearanceLightNavigationBars = !darkTheme
        }
    }
    MaterialTheme(
        colorScheme = colors, typography = AppTypography,
        shapes = Shapes(small = RoundedCornerShape(12.dp), medium = RoundedCornerShape(20.dp),
            large = RoundedCornerShape(28.dp), extraLarge = RoundedCornerShape(32.dp)),
        content = content
    )
}
