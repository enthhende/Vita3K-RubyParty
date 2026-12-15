package org.vita3k.emulator.ui.screens.settings

import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import org.vita3k.emulator.R
import org.vita3k.emulator.data.ResearchAudioSettings

@Composable
internal fun ResearchAudioSettingsSection(onShowHelp: (SettingsHelpEntry) -> Unit) {
    val context = LocalContext.current
    val options = listOf(
        ResearchAudioSettings.NGS to R.string.rpv_ngs,
        ResearchAudioSettings.SBR to R.string.rpv_sbr
    )
    SettingsSectionCard(title = stringResource(R.string.rpv_audio_title),
        summary = stringResource(R.string.rpv_restart), help = null, onShowHelp = onShowHelp) {
        for ((key, label) in options) {
            var value by remember(key) { mutableStateOf(ResearchAudioSettings.enabled(context, key)) }
            val title = stringResource(label)
            SettingsToggleRow(title = title, checked = value,
                onCheckedChange = {
                    ResearchAudioSettings.store(context, key, it)
                    value = it
                },
                help = SettingsHelpEntry(title = title, body = stringResource(R.string.rpv_restart)),
                onShowHelp = onShowHelp)
        }
        val on = stringResource(R.string.rpv_on)
        val off = stringResource(R.string.rpv_off)
        fun active(key: String) = if (ResearchAudioSettings.startedWith[key] == true) on else off
        Text(stringResource(R.string.rpv_current, active(ResearchAudioSettings.NGS), active(ResearchAudioSettings.SBR)))
    }
}
