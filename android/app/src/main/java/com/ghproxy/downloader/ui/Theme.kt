package com.ghproxy.downloader.ui

import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Shapes
import androidx.compose.material3.Typography
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp

private val LightColors = lightColorScheme(
    primary = Color(0xFF2563EB),
    onPrimary = Color.White,
    primaryContainer = Color(0xFFDBE6FF),
    onPrimaryContainer = Color(0xFF0B2A6B),
    secondary = Color(0xFF4B5E86),
    onSecondary = Color.White,
    secondaryContainer = Color(0xFFE3E9F5),
    onSecondaryContainer = Color(0xFF1B2540),
    tertiary = Color(0xFF0F766E),
    onTertiary = Color.White,
    tertiaryContainer = Color(0xFFCCFBF1),
    onTertiaryContainer = Color(0xFF134E4A),
    background = Color(0xFFF4F6FB),
    onBackground = Color(0xFF141A24),
    surface = Color(0xFFFFFFFF),
    onSurface = Color(0xFF141A24),
    surfaceVariant = Color(0xFFEDF1F8),
    onSurfaceVariant = Color(0xFF5A6577),
    surfaceContainerLowest = Color(0xFFFFFFFF),
    surfaceContainerLow = Color(0xFFF8FAFD),
    surfaceContainer = Color(0xFFF1F4FA),
    surfaceContainerHigh = Color(0xFFEBEFF7),
    surfaceContainerHighest = Color(0xFFE4E9F2),
    outline = Color(0xFFC9D2E0),
    outlineVariant = Color(0xFFE1E7F0),
    error = Color(0xFFDC2626),
    onError = Color.White,
    errorContainer = Color(0xFFFEE2E2),
    onErrorContainer = Color(0xFF7F1D1D)
)

private val DarkColors = darkColorScheme(
    primary = Color(0xFF7FA8FF),
    onPrimary = Color(0xFF0B2A6B),
    primaryContainer = Color(0xFF1D3A78),
    onPrimaryContainer = Color(0xFFD6E2FF),
    secondary = Color(0xFFB3C3E6),
    onSecondary = Color(0xFF1D2B48),
    secondaryContainer = Color(0xFF2A3756),
    onSecondaryContainer = Color(0xFFD9E2FB),
    tertiary = Color(0xFF5EEAD4),
    onTertiary = Color(0xFF134E4A),
    tertiaryContainer = Color(0xFF115E59),
    onTertiaryContainer = Color(0xFFCCFBF1),
    background = Color(0xFF0F141B),
    onBackground = Color(0xFFE6EAF2),
    surface = Color(0xFF161D27),
    onSurface = Color(0xFFE6EAF2),
    surfaceVariant = Color(0xFF1E2734),
    onSurfaceVariant = Color(0xFF9AA7BA),
    surfaceContainerLowest = Color(0xFF0B0F15),
    surfaceContainerLow = Color(0xFF131922),
    surfaceContainer = Color(0xFF161D27),
    surfaceContainerHigh = Color(0xFF1C2430),
    surfaceContainerHighest = Color(0xFF232D3B),
    outline = Color(0xFF3A4657),
    outlineVariant = Color(0xFF2A3442),
    error = Color(0xFFF87171),
    onError = Color(0xFF450A0A),
    errorContainer = Color(0xFF5B1D1D),
    onErrorContainer = Color(0xFFFECACA)
)

private val AppTypography = Typography(
    headlineSmall = Typography().headlineSmall.copy(fontWeight = FontWeight.Bold, fontSize = 22.sp, letterSpacing = 0.sp),
    titleMedium = Typography().titleMedium.copy(fontWeight = FontWeight.SemiBold, fontSize = 16.sp),
    titleSmall = Typography().titleSmall.copy(fontWeight = FontWeight.SemiBold, fontSize = 14.sp),
    bodyMedium = Typography().bodyMedium.copy(fontSize = 14.sp),
    bodySmall = Typography().bodySmall.copy(fontSize = 12.sp),
    labelSmall = Typography().labelSmall.copy(fontSize = 11.sp)
)

private val AppShapes = Shapes(
    extraSmall = RoundedCornerShape(8.dp),
    small = RoundedCornerShape(10.dp),
    medium = RoundedCornerShape(14.dp),
    large = RoundedCornerShape(20.dp),
    extraLarge = RoundedCornerShape(26.dp)
)

@Composable
fun GHProxyTheme(
    darkTheme: Boolean = isSystemInDarkTheme(),
    content: @Composable () -> Unit
) {
    MaterialTheme(
        colorScheme = if (darkTheme) DarkColors else LightColors,
        typography = AppTypography,
        shapes = AppShapes,
        content = content
    )
}

val successColor: Color
    @Composable get() = if (isSystemInDarkTheme()) Color(0xFF4ADE80) else Color(0xFF16A34A)
