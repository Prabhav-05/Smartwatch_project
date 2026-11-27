package com.smartwatch.companion

import androidx.activity.ComponentActivity
import androidx.compose.material3.ColorScheme
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.*
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.unit.Density
import androidx.compose.ui.test.*
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.core.graphics.ColorUtils
import androidx.lifecycle.ViewModelProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.runBlocking
import org.junit.Assert.*
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import java.util.concurrent.atomic.AtomicInteger

/** UI-only tests on an isolated emulator. No watch, accounts or user data. */
@RunWith(AndroidJUnit4::class)
class CompanionUiTest {
    @get:Rule val compose = createAndroidComposeRule<ComponentActivity>()
    private lateinit var model: MainViewModel
    private val reconnects = AtomicInteger()

    private fun launch(fontScale: Float? = null) {
        model = ViewModelProvider(compose.activity)[MainViewModel::class.java]
        compose.setContent {
            val mode by model.appTheme.collectAsState()
            val density = LocalDensity.current
            CompositionLocalProvider(LocalDensity provides (fontScale?.let { Density(density.density, it) } ?: density)) {
            SmartWatchTheme(darkTheme = mode == 2) {
                CompanionApp(model, {}, {}, {}, { reconnects.incrementAndGet() }, {})
            }
            }
        }
    }
    private fun open(label: String) {
        compose.onNodeWithTag("page-list").performScrollToNode(hasText(label))
        compose.onNodeWithText(label).performClick()
        compose.waitForIdle()
    }

    @Test fun allDestinationsAndDeviceDetailsAreReachable() {
        launch()
        compose.onNodeWithText("DAILY MOVEMENT").assertIsDisplayed()
        compose.onNodeWithText("Activity").performClick()
        compose.onNodeWithText("Your week in steps").assertIsDisplayed()
        compose.onNodeWithText("Watch").performClick()
        open("Display & brightness")
        compose.onNodeWithText("Time-based brightness").assertExists()
        compose.onNodeWithContentDescription("Brightness").assertExists()
        compose.onNodeWithContentDescription("Back").performClick()
        open("Agenda & watch guide")
        compose.onNodeWithText("Agenda").assertExists()
        compose.onNodeWithContentDescription("Back").performClick()
        open("Remote camera")
        compose.onNodeWithText("Camera access").assertExists()
        compose.onNodeWithContentDescription("Back").performClick()
        open("Firmware update")
        compose.onNodeWithText("Choose firmware.bin").assertExists()
        compose.onNodeWithContentDescription("Back").performClick()
        // The Watch tab deliberately restores its previous scroll position.
        compose.onNodeWithTag("page-list").performScrollToIndex(0)
        compose.onNodeWithText("My watch").assertIsDisplayed()
    }

    @Test fun connectionActionsStillInvokeTheExistingCallback() {
        launch()
        compose.onNodeWithText("Watch").performClick()
        open("Connection")
        compose.onNodeWithText("Retry").performClick()
        assertEquals(1, reconnects.get())
        compose.onNodeWithText("Connect paired watch").assertExists()
        compose.onNodeWithText("Bluetooth settings").assertExists()
    }

    @Test fun appearancePersistsAndCanReturnToSettings() {
        launch()
        var originalMode = 0
        compose.runOnIdle { originalMode = model.appTheme.value }
        val targetMode = if (originalMode == 2) 1 else 2
        val targetLabel = if (targetMode == 2) "Dark" else "Light"
        compose.onNodeWithText("Settings").performClick()
        open("App appearance")
        compose.onNodeWithText(targetLabel).performClick()
        compose.waitUntil(5_000) { model.appTheme.value == targetMode }
        compose.onNodeWithContentDescription("Back").performClick()
        open("App appearance")
        compose.onNodeWithText(targetLabel).assertIsSelected()
        compose.onNodeWithText(listOf("Follow system", "Light", "Dark")[originalMode]).performClick()
        compose.waitUntil(5_000) { model.appTheme.value == originalMode }
    }

    @Test fun testMessageDraftSurvivesLeavingTheDetail() {
        launch()
        compose.onNodeWithText("Settings").performClick()
        open("Watch tools")
        compose.onNodeWithText("Message").performTextReplacement("Draft kept while navigating")
        compose.onNodeWithContentDescription("Back").performClick()
        open("Watch tools")
        compose.onNodeWithText("Draft kept while navigating").assertExists()
        // No Send click: tests never manufacture a watch notification.
    }

    @Test fun brightnessButtonsUseTheExistingSettingBinding() {
        launch()
        compose.onNodeWithText("Watch").performClick()
        open("Display & brightness")
        var original = 0
        compose.runOnIdle { original = model.brightness.value }
        if (original <= 95) {
            compose.onNodeWithContentDescription("Increase brightness").performClick()
            compose.waitUntil(5_000) { model.brightness.value == original + 5 }
            compose.onNodeWithContentDescription("Decrease brightness").performClick()
        } else {
            compose.onNodeWithContentDescription("Decrease brightness").performClick()
            compose.waitUntil(5_000) { model.brightness.value == original - 5 }
            compose.onNodeWithContentDescription("Increase brightness").performClick()
        }
        compose.waitUntil(5_000) { model.brightness.value == original }
    }

    @Test fun semanticTextPairsMeetContrastInBothThemes() {
        var dark by mutableStateOf(false)
        var scheme: ColorScheme? = null
        compose.setContent { SmartWatchTheme(darkTheme = dark) {
            val colors = MaterialTheme.colorScheme
            SideEffect { scheme = colors }
            DailyMovementCard(4200, 8000) {}
        } }
        repeat(2) { index ->
            compose.runOnIdle { dark = index == 1 }
            compose.waitForIdle()
            val c = scheme!!
            for ((foreground, background) in listOf(c.onSurface to c.surface, c.onSurfaceVariant to c.surface,
                c.onSurfaceVariant to c.surfaceVariant, c.onPrimary to c.primary,
                c.onPrimaryContainer to c.primaryContainer, c.onErrorContainer to c.errorContainer)) {
                assertTrue("Text contrast must be at least 4.5:1", ColorUtils.calculateContrast(foreground.toArgb(), background.toArgb()) >= 4.5)
            }
        }
    }

    @Test fun appAppearanceDoesNotChangeWatchConfiguration() = runBlocking {
        val settings = SettingsManager(InstrumentationRegistry.getInstrumentation().targetContext)
        val before = settings.watchSettingsFlow.first()
        val originalMode = settings.appThemeFlow.first()
        val originalDynamic = settings.dynamicColorsFlow.first()
        try {
            settings.setAppTheme(if (originalMode == 2) 1 else 2)
            settings.setDynamicColors(!originalDynamic)
            assertEquals(before, settings.watchSettingsFlow.first())
        } finally {
            settings.setAppTheme(originalMode)
            settings.setDynamicColors(originalDynamic)
        }
    }

    @Test fun cancellingQuietHoursEditorKeepsTheSavedSchedule() {
        launch()
        compose.onNodeWithText("Settings").performClick()
        open("Do not disturb")
        val originallyEnabled = model.dndEnabled.value
        val hour = model.dndStartHour.value
        val minute = model.dndStartMin.value
        if (!originallyEnabled) {
            compose.onNodeWithContentDescription("Scheduled do not disturb").performClick()
            compose.waitUntil(5_000) { model.dndEnabled.value }
        }
        compose.onNodeWithContentDescription("Set quiet hours start").performClick()
        compose.onNodeWithText("Quiet hours start").assertExists()
        compose.onNodeWithText("Cancel").performClick()
        compose.runOnIdle {
            assertEquals(hour, model.dndStartHour.value)
            assertEquals(minute, model.dndStartMin.value)
        }
        if (!originallyEnabled) compose.onNodeWithContentDescription("Scheduled do not disturb").performClick()
    }

    @Test fun healthSharingScreenIsReachableWithoutEnablingIt() {
        launch()
        compose.onNodeWithText("Settings").performClick()
        open("Health Connect")
        compose.onNodeWithText("Share your steps").assertExists()
        compose.onNodeWithText("Connect Google Fit").assertExists()
        compose.onNodeWithText("Connect Health Connect").assertExists()
    }

    @Test fun nativeHealthConnectAcceptsRepeatedDailyUpserts() = runBlocking {
        org.junit.Assume.assumeTrue(android.os.Build.VERSION.SDK_INT >= 34)
        val context = InstrumentationRegistry.getInstrumentation().targetContext
        org.junit.Assume.assumeTrue(HealthStepSync.permitted(context))
        val enabled = HealthStepSync.enabled(context)
        try {
            HealthStepSync.setEnabled(context, true)
            HealthStepSync.sync(context, force = true)
            assertTrue(HealthStepSync.status.value, HealthStepSync.status.value.contains("steps shared"))
            HealthStepSync.sync(context, force = true)
            assertTrue(HealthStepSync.status.value, HealthStepSync.status.value.contains("steps shared"))
        } finally { HealthStepSync.setEnabled(context, enabled) }
    }

    @Test fun allAccentPalettesHaveReadableText() {
        for (accent in AppAccent.values()) for (dark in listOf(false, true)) {
            val c = appColorScheme(dark, accent)
            for ((fg, bg) in listOf(c.onPrimary to c.primary, c.onPrimaryContainer to c.primaryContainer)) {
                assertTrue("${accent.title} dark=$dark", ColorUtils.calculateContrast(fg.toArgb(), bg.toArgb()) >= 4.5)
            }
        }
    }

    @Test fun enlargedTextUsesReadableNativeDrawerNavigation() {
        launch(fontScale = 2f)
        compose.onNodeWithContentDescription("Open navigation").performClick()
        compose.onNodeWithText("Activity").performClick()
        compose.onNodeWithText("Your week in steps").assertExists()
        compose.onNodeWithContentDescription("Open navigation").performClick()
        compose.onNodeWithText("Watch").performClick()
        compose.onNodeWithText("My watch").assertExists()
        compose.onNodeWithContentDescription("Open navigation").performClick()
        compose.onNodeWithText("Settings").performClick()
        compose.onNodeWithText("Personalize").assertExists()
    }
}
