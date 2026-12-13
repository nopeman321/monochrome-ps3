package st.monochrome.ps3companion

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Color
import android.net.Uri
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.view.View
import android.webkit.WebChromeClient
import android.webkit.WebResourceRequest
import android.webkit.WebSettings
import android.webkit.WebView
import android.webkit.WebViewClient
import android.widget.Button
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.ProgressBar
import android.widget.TextView
import androidx.activity.OnBackPressedCallback
import androidx.appcompat.app.AppCompatActivity
import com.journeyapps.barcodescanner.ScanContract
import com.journeyapps.barcodescanner.ScanOptions
import org.json.JSONObject
import org.json.JSONTokener
import java.io.BufferedReader
import java.io.InputStreamReader
import java.net.HttpURLConnection
import java.net.URL
import java.nio.charset.StandardCharsets
import java.util.concurrent.Executors

class MainActivity : AppCompatActivity() {

    private lateinit var startPanel: LinearLayout
    private lateinit var webPanel: LinearLayout
    private lateinit var btnScanQr: Button
    private lateinit var btnUseSaved: Button
    private lateinit var etPs3Url: EditText
    private lateinit var btnConnectManual: Button
    private lateinit var tvStartError: TextView

    private lateinit var tvPs3Target: TextView
    private lateinit var tvWebStatus: TextView
    private lateinit var btnResetSession: Button
    private lateinit var btnBackStart: Button
    private lateinit var btnRetrySend: Button
    private lateinit var webProgress: ProgressBar
    private lateinit var webView: WebView

    private val mainHandler = Handler(Looper.getMainLooper())
    private val ioExecutor = Executors.newSingleThreadExecutor()

    private var ps3BaseUrl: String = ""
    private var pollingActive = false
    private var sendingInFlight = false
    private var pairedDone = false
    private var lastPendingPayload: String? = null
    private val rejectedSessions = HashSet<String>()

    private val prefs by lazy {
        getSharedPreferences("monochrome_companion", Context.MODE_PRIVATE)
    }

    private val scanLauncher = registerForActivityResult(ScanContract()) { result ->
        val raw = result.contents?.trim()
        if (!raw.isNullOrEmpty()) {
            val normalized = normalizePs3Url(raw)
            if (normalized != null) {
                openWebPairing(normalized)
            } else {
                showStartError("QR no válido para PS3: $raw")
            }
        }
    }

    private val pollRunnable = object : Runnable {
        override fun run() {
            if (!pollingActive || pairedDone || sendingInFlight) return
            checkLocalStorageSession()
            mainHandler.postDelayed(this, 1000L)
        }
    }

    @SuppressLint("SetJavaScriptEnabled")
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.activity_main)

        startPanel = findViewById(R.id.startPanel)
        webPanel = findViewById(R.id.webPanel)
        btnScanQr = findViewById(R.id.btnScanQr)
        btnUseSaved = findViewById(R.id.btnUseSaved)
        etPs3Url = findViewById(R.id.etPs3Url)
        btnConnectManual = findViewById(R.id.btnConnectManual)
        tvStartError = findViewById(R.id.tvStartError)

        tvPs3Target = findViewById(R.id.tvPs3Target)
        tvWebStatus = findViewById(R.id.tvWebStatus)
        btnResetSession = findViewById(R.id.btnResetSession)
        btnBackStart = findViewById(R.id.btnBackStart)
        btnRetrySend = findViewById(R.id.btnRetrySend)
        webProgress = findViewById(R.id.webProgress)
        webView = findViewById(R.id.webView)

        configureWebView()
        refreshSavedButton()

        btnScanQr.setOnClickListener { launchQrScanner() }

        btnUseSaved.setOnClickListener {
            val saved = prefs.getString(KEY_PS3_URL, null)
            val norm = saved?.let { normalizePs3Url(it) }
            if (norm != null) {
                openWebPairing(norm)
            } else {
                showStartError("No hay dirección PS3 guardada.")
            }
        }

        btnConnectManual.setOnClickListener {
            val norm = normalizePs3Url(etPs3Url.text.toString())
            if (norm != null) {
                openWebPairing(norm)
            } else {
                showStartError("Dirección inválida. Ejemplo: http://192.168.18.103:8765")
            }
        }

        btnBackStart.setOnClickListener { returnToStart() }

        btnResetSession.setOnClickListener {
            pairedDone = false
            sendingInFlight = false
            lastPendingPayload = null
            btnRetrySend.visibility = View.GONE
            setWebStatus("Limpiando sesión anterior y recargando...", "#74C0FC")
            webView.evaluateJavascript("localStorage.removeItem('playback-session');", null)
            webView.loadUrl(MONOCHROME_URL)
            startPolling()
        }

        btnRetrySend.setOnClickListener {
            val payload = lastPendingPayload
            if (payload != null && !sendingInFlight) {
                btnRetrySend.visibility = View.GONE
                sendTokenToPs3(payload, extractSessionKey(payload))
            }
        }

        onBackPressedDispatcher.addCallback(this, object : OnBackPressedCallback(true) {
            override fun handleOnBackPressed() {
                if (webPanel.visibility == View.VISIBLE) {
                    if (webView.canGoBack()) {
                        webView.goBack()
                    } else {
                        returnToStart()
                    }
                } else {
                    isEnabled = false
                    onBackPressedDispatcher.onBackPressed()
                }
            }
        })
    }

    override fun onDestroy() {
        stopPolling()
        webView.destroy()
        ioExecutor.shutdownNow()
        super.onDestroy()
    }

    private fun refreshSavedButton() {
        val saved = prefs.getString(KEY_PS3_URL, null)
        if (!saved.isNullOrBlank()) {
            btnUseSaved.visibility = View.VISIBLE
            btnUseSaved.text = "USAR PS3 GUARDADA ($saved)"
            if (etPs3Url.text.isNullOrBlank()) {
                etPs3Url.setText(saved)
            }
        } else {
            btnUseSaved.visibility = View.GONE
        }
    }

    private fun showStartError(msg: String) {
        tvStartError.text = msg
        tvStartError.visibility = View.VISIBLE
    }

    private fun launchQrScanner() {
        tvStartError.visibility = View.GONE
        val opts = ScanOptions().apply {
            setDesiredBarcodeFormats(ScanOptions.QR_CODE)
            setPrompt("Apunta al código QR en tu PS3")
            setBeepEnabled(false)
            setOrientationLocked(true)
            setCaptureActivity(PortraitCaptureActivity::class.java)
        }
        scanLauncher.launch(opts)
    }

    @SuppressLint("SetJavaScriptEnabled")
    private fun configureWebView() {
        val ws = webView.settings
        ws.javaScriptEnabled = true
        ws.domStorageEnabled = true
        ws.databaseEnabled = true
        ws.mediaPlaybackRequiresUserGesture = false
        ws.mixedContentMode = WebSettings.MIXED_CONTENT_COMPATIBILITY_MODE
        ws.userAgentString = ws.userAgentString.replace("; wv)", ")")

        webView.webChromeClient = object : WebChromeClient() {
            override fun onProgressChanged(view: WebView?, newProgress: Int) {
                if (newProgress in 1..99) {
                    webProgress.visibility = View.VISIBLE
                    webProgress.progress = newProgress
                } else {
                    webProgress.visibility = View.GONE
                }
            }
        }

        webView.webViewClient = object : WebViewClient() {
            override fun shouldOverrideUrlLoading(view: WebView?, request: WebResourceRequest?): Boolean {
                return false
            }

            override fun onPageFinished(view: WebView?, url: String?) {
                super.onPageFinished(view, url)
                if (webPanel.visibility == View.VISIBLE && !pairedDone) {
                    startPolling()
                }
            }
        }
    }

    private fun openWebPairing(normalizedUrl: String) {
        ps3BaseUrl = normalizedUrl
        prefs.edit().putString(KEY_PS3_URL, normalizedUrl).apply()
        tvStartError.visibility = View.GONE

        pairedDone = false
        sendingInFlight = false
        lastPendingPayload = null
        rejectedSessions.clear()
        btnRetrySend.visibility = View.GONE

        val hostLabel = normalizedUrl.removePrefix("http://").removePrefix("https://")
        tvPs3Target.text = "PS3: $hostLabel"
        setWebStatus("Reproduce cualquier tema en monochrome.st...", "#74C0FC")

        startPanel.visibility = View.GONE
        webPanel.visibility = View.VISIBLE

        webView.loadUrl(MONOCHROME_URL)
        startPolling()
    }

    private fun returnToStart() {
        stopPolling()
        webView.stopLoading()
        webView.loadUrl("about:blank")
        webPanel.visibility = View.GONE
        startPanel.visibility = View.VISIBLE
        refreshSavedButton()
    }

    private fun startPolling() {
        mainHandler.removeCallbacks(pollRunnable)
        pollingActive = true
        mainHandler.postDelayed(pollRunnable, 800L)
    }

    private fun stopPolling() {
        pollingActive = false
        mainHandler.removeCallbacks(pollRunnable)
    }

    private fun setWebStatus(msg: String, hexColor: String) {
        tvWebStatus.text = msg
        tvWebStatus.setTextColor(Color.parseColor(hexColor))
    }

    private fun checkLocalStorageSession() {
        val curUrl = webView.url ?: return
        if (!curUrl.startsWith("https://monochrome.st")) return

        webView.evaluateJavascript("localStorage.getItem('playback-session')") { raw ->
            if (!pollingActive || pairedDone || sendingInFlight) return@evaluateJavascript
            val payload = unwrapJsString(raw) ?: return@evaluateJavascript
            val sessionKey = extractSessionKey(payload) ?: return@evaluateJavascript
            if (rejectedSessions.contains(sessionKey)) return@evaluateJavascript

            if (!isSessionPayloadFresh(payload)) {
                rejectedSessions.add(sessionKey)
                webView.evaluateJavascript("localStorage.removeItem('playback-session');", null)
                setWebStatus("Sesión caducada limpiada. Reproduce un tema en monochrome.st...", "#FFD43B")
                return@evaluateJavascript
            }

            sendTokenToPs3(payload, sessionKey)
        }
    }

    private fun sendTokenToPs3(payload: String, sessionKey: String?) {
        sendingInFlight = true
        lastPendingPayload = payload
        setWebStatus("Sesión detectada. Enviando a tu PS3...", "#FFD43B")

        val targetUrl = "$ps3BaseUrl/api/token"
        ioExecutor.execute {
            var code = -1
            var errMsg = ""
            try {
                val conn = (URL(targetUrl).openConnection() as HttpURLConnection).apply {
                    requestMethod = "POST"
                    connectTimeout = 4000
                    readTimeout = 8000
                    doOutput = true
                    setRequestProperty("Content-Type", "text/plain; charset=utf-8")
                }
                conn.outputStream.use { os ->
                    os.write(payload.toByteArray(StandardCharsets.UTF_8))
                }
                code = conn.responseCode
                val stream = if (code in 200..299) conn.inputStream else conn.errorStream
                val body = stream?.let { BufferedReader(InputStreamReader(it)).readText() } ?: ""
                conn.disconnect()
                if (body.isNotEmpty()) {
                    val j = runCatching { JSONObject(body) }.getOrNull()
                    if (j != null && j.has("error")) {
                        errMsg = j.optString("error", "")
                    }
                }
            } catch (e: Exception) {
                errMsg = e.localizedMessage ?: "Error de red"
            }

            mainHandler.post {
                sendingInFlight = false
                if (webPanel.visibility != View.VISIBLE) return@post

                if (code in 200..299) {
                    pairedDone = true
                    stopPolling()
                    btnRetrySend.visibility = View.GONE
                    setWebStatus("¡Sesión activada en tu PS3! Ya puedes volver al televisor.", "#8CE99A")
                    webView.evaluateJavascript(
                        "document.querySelectorAll('audio,video').forEach(function(m){m.pause();});",
                        null
                    )
                } else if (code == 401 || code == 400) {
                    if (sessionKey != null) rejectedSessions.add(sessionKey)
                    webView.evaluateJavascript("localStorage.removeItem('playback-session');", null)
                    val shown = if (errMsg.isNotBlank()) errMsg else "Token rechazado ($code)."
                    setWebStatus("$shown Reproduce un tema nuevo en monochrome.st.", "#FFA8A8")
                } else {
                    stopPolling()
                    btnRetrySend.visibility = View.VISIBLE
                    setWebStatus("No se pudo conectar a $ps3BaseUrl ($errMsg). Toca Reintentar.", "#FFA8A8")
                }
            }
        }
    }

    private fun unwrapJsString(raw: String?): String? {
        if (raw.isNullOrBlank() || raw == "null") return null
        return try {
            val v = JSONTokener(raw).nextValue()
            (v as? String)?.takeIf { it.isNotBlank() }
        } catch (_: Exception) {
            null
        }
    }

    private fun extractSessionKey(payload: String): String? {
        return try {
            val obj = JSONObject(payload)
            obj.optString("session", "").takeIf { it.length >= 8 }
        } catch (_: Exception) {
            payload.trim().takeIf { it.length >= 8 }
        }
    }

    private fun isSessionPayloadFresh(payload: String): Boolean {
        return try {
            val obj = JSONObject(payload)
            val exp = obj.optLong("expires", 0L)
            if (exp <= 0L) true else (exp - 60L) > (System.currentTimeMillis() / 1000L)
        } catch (_: Exception) {
            true
        }
    }

    private fun normalizePs3Url(input: String): String? {
        var s = input.trim()
        if (s.isEmpty()) return null
        if (!s.startsWith("http://") && !s.startsWith("https://")) {
            s = "http://$s"
        }
        val uri = Uri.parse(s)
        val scheme = uri.scheme?.lowercase() ?: return null
        if (scheme != "http" && scheme != "https") return null
        val host = uri.host ?: return null
        val port = if (uri.port > 0) ":${uri.port}" else ":8765"
        return "$scheme://$host$port"
    }

    companion object {
        private const val MONOCHROME_URL = "https://monochrome.st"
        private const val KEY_PS3_URL = "ps3_base_url"
    }
}
