package com.ghproxy.downloader

import android.content.Intent
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.viewModels
import com.ghproxy.downloader.ui.GHProxyTheme
import com.ghproxy.downloader.ui.HomeScreen

class MainActivity : ComponentActivity() {
    private val vm: AppViewModel by viewModels()

    override fun onCreate(savedInstanceState: Bundle?) {
        enableEdgeToEdge()
        super.onCreate(savedInstanceState)
        setContent {
            GHProxyTheme {
                HomeScreen(vm)
            }
        }
        if (savedInstanceState == null) handleIntent(intent)
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        setIntent(intent)
        handleIntent(intent)
    }

    /** Accepts shared text (ACTION_SEND) or a VIEW url and feeds it into the link box. */
    private fun handleIntent(intent: Intent?) {
        if (intent == null) return
        val text: String? = when (intent.action) {
            Intent.ACTION_SEND -> intent.getStringExtra(Intent.EXTRA_TEXT)
            Intent.ACTION_VIEW -> intent.dataString
            else -> null
        }
        val link = extractLink(text) ?: return
        vm.submitLink(link)
    }

    private fun extractLink(text: String?): String? {
        if (text.isNullOrBlank()) return null
        val trimmed = text.trim()
        val m = Regex("https?://\\S+").find(trimmed)
        if (m != null) return m.value.trimEnd(',', '，', '。', '；', ')', '）')
        return if (trimmed.contains('/') && !trimmed.contains(' ')) trimmed else null
    }
}
