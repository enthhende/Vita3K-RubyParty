package org.vita3k.emulator.data

import android.content.Context
import android.system.Os
import android.util.Log

/** RubyParty audio fixes, on by default. Stored changes take effect on the next app start. */
internal object ResearchAudioSettings {
    const val NGS = "private_ngs_racks"
    const val SBR = "aac_sbr_output"
    private const val STORE = "rpv_audio_v1"
    private val keys = setOf(NGS, SBR)
    var startedWith: Map<String, Boolean> = emptyMap()
        private set

    private fun preferences(context: Context) =
        context.getSharedPreferences(STORE, Context.MODE_PRIVATE)

    fun enabled(context: Context, key: String): Boolean {
        require(key in keys)
        return preferences(context).getBoolean(key, true)
    }

    fun store(context: Context, key: String, enabled: Boolean) {
        require(key in keys)
        check(preferences(context).edit().putBoolean(key, enabled).commit())
    }

    fun applyAtProcessStart(context: Context) {
        startedWith = keys.associateWith { enabled(context, it) }
        val ngs = startedWith.getValue(NGS)
        val sbr = startedWith.getValue(SBR)
        Os.setenv("VITA3K_PRIVATE_NGS_RACKS", if (ngs) "1" else "0", true)
        Os.setenv("VITA3K_AAC_SBR_OUTPUT", if (sbr) "1" else "0", true)
        for (name in listOf("VITA3K_NGS_RACK_TRACE", "VITA3K_NGS_PROBE_OFFSET", "VITA3K_VOICE_TRACE", "VITA3K_MEDIA_TRACE"))
            Os.unsetenv(name)
        Log.i("RPV", "process_start private_ngs_racks=$ngs aac_sbr_output=$sbr")
    }
}
