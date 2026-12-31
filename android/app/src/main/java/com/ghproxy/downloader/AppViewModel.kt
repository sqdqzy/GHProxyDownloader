package com.ghproxy.downloader

import android.app.Application
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.net.Uri
import androidx.core.content.FileProvider
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.ghproxy.downloader.core.DownloadOutcome
import com.ghproxy.downloader.core.DownloadStatus
import com.ghproxy.downloader.core.DownloadTask
import com.ghproxy.downloader.core.Format
import com.ghproxy.downloader.core.GhFileType
import com.ghproxy.downloader.core.LinkParser
import com.ghproxy.downloader.core.Mirrors
import com.ghproxy.downloader.core.ParseStatus
import com.ghproxy.downloader.core.ParsedLink
import com.ghproxy.downloader.core.SpeedResult
import com.ghproxy.downloader.core.SpeedState
import com.ghproxy.downloader.core.SpeedTester
import com.ghproxy.downloader.data.HistStatus
import com.ghproxy.downloader.data.HistoryItem
import com.ghproxy.downloader.data.HistoryStore
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import java.io.File

enum class Tone { NEUTRAL, INFO, SUCCESS, DANGER }

enum class ExportAction { NONE, NEW_DOWNLOAD, RETRY }

data class RouteRow(
    val routeIndex: Int,
    val name: String,
    val state: SpeedState = SpeedState.IDLE,
    val speedMbps: Double = -1.0,
    val latencyMs: Int = -1,
    val note: String = "等待测速",
    val isBest: Boolean = false
) {
    val statusText: String
        get() = when (state) {
            SpeedState.IDLE -> "等待测速"
            SpeedState.TESTING -> "测速中…"
            SpeedState.OK -> "可用"
            SpeedState.FAILED -> "失败"
            SpeedState.CANCELED -> "已取消"
        }
    val speedText: String
        get() = if (state == SpeedState.OK && speedMbps >= 0) Format.speed(speedMbps) else "—"
    val latencyText: String
        get() = if ((state == SpeedState.OK || state == SpeedState.FAILED) && latencyMs >= 0) "$latencyMs ms" else "—"
}

data class ToastMsg(val id: Long, val text: String)

data class UiState(
    val linkInput: String = "",
    val parsed: ParsedLink = ParsedLink(),
    val threads: Int = 8,
    val selectedTab: Int = 0,
    val testing: Boolean = false,
    val testedCount: Int = 0,
    val rows: List<RouteRow> = defaultRows(),
    val selectedRoute: Int = -1,
    val selectedSpeed: Double = -1.0,
    val hasResults: Boolean = false,
    val speedHint: String = "",
    val routeLabel: String = "优选线路：自动测速后选择最快线路（GitHub 直连 + 34 个镜像）",
    val routeLabelAccent: Boolean = false,
    val statusText: String = "就绪：输入 GitHub 链接后会自动解析并测速",
    val statusTone: Tone = Tone.NEUTRAL,
    val speedLabel: String = "",
    val progress: Float = 0f,
    val progressTone: Tone = Tone.INFO,
    val downloading: Boolean = false,
    val activeHistoryId: Int = 0,
    val history: List<HistoryItem> = emptyList(),
    val toast: ToastMsg? = null
) {
    val parseLabel: String
        get() = when (parsed.status) {
            ParseStatus.OK -> "已解析：${parsed.message}"
            ParseStatus.INVALID -> "无法解析：${parsed.message}"
            ParseStatus.EMPTY -> "支持 Release 资源、仓库源码包、blob/raw 文件及 owner/repo 简写；带镜像前缀的链接会自动还原"
        }
}

private fun defaultOrder(): List<Int> = listOf(Mirrors.ROUTE_DIRECT) + (0 until Mirrors.MIRROR_COUNT).toList()

private fun defaultRows(): List<RouteRow> = defaultOrder().map { RouteRow(it, Mirrors.routeName(it)) }

class AppViewModel(app: Application) : AndroidViewModel(app) {

    private val prefs = app.getSharedPreferences("ghproxy", Context.MODE_PRIVATE)
    private val historyStore = HistoryStore(File(app.filesDir, "history.tsv"))
    private val toastSeq = java.util.concurrent.atomic.AtomicLong(0)

    private val _state = MutableStateFlow(
        UiState(threads = prefs.getInt("threads", 8).coerceIn(1, 16))
    )
    val state: StateFlow<UiState> = _state.asStateFlow()

    private var parseJob: Job? = null
    private var speedJob: Job? = null
    private var currentTester: SpeedTester? = null
    @Volatile private var testRunId = 0
    private var testTargetUrl = ""
    @Volatile private var testForRetry = false
    private var exportAction = ExportAction.NONE
    private var pendingRetryId = 0

    private var downloadJob: Job? = null
    private var progressJob: Job? = null
    private var currentTask: DownloadTask? = null
    private var dlStartMs = 0L

    private val downloadDir: File
        get() {
            val base = getApplication<Application>().getExternalFilesDir(null)
                ?: getApplication<Application>().filesDir
            return File(base, "download").apply { mkdirs() }
        }

    init {
        val loaded = historyStore.load()
        _state.update { it.copy(history = loaded) }
        historyStore.save(loaded) // persists DOWNLOADING -> INTERRUPTED conversion
    }

    override fun onCleared() {
        currentTester?.cancel()
        currentTask?.cancel()
        super.onCleared()
    }

    // ------------------------------------------------------------------
    // Link input / parsing
    // ------------------------------------------------------------------
    fun onLinkInputChange(text: String) {
        _state.update { it.copy(linkInput = text) }
        parseJob?.cancel()
        parseJob = viewModelScope.launch {
            delay(280)
            parseNow()
        }
    }

    /** Applies a link immediately (used for intents/paste shortcuts). */
    fun submitLink(text: String) {
        parseJob?.cancel()
        _state.update { it.copy(linkInput = text) }
        parseNow()
    }

    fun clearLink() {
        parseJob?.cancel()
        _state.update { it.copy(linkInput = "") }
        parseNow()
    }

    private fun parseNow() {
        val s = _state.value
        val text = s.linkInput
        val np = LinkParser.parse(text)
        val old = s.parsed
        val changed = if (np.ok && old.ok) np.canonical != old.canonical else np.status != old.status

        _state.update { it.copy(parsed = np) }
        if (!changed) return

        // Link changed: previous results/selection are no longer valid.
        exportAction = ExportAction.NONE
        pendingRetryId = 0
        testForRetry = false
        val busy = s.downloading

        if (busy) {
            // A download is running: just drop the old test, keep download UI.
            cancelTestInternal()
            _state.update {
                it.copy(
                    testing = false, testedCount = 0, rows = defaultRows(),
                    selectedRoute = -1, selectedSpeed = -1.0, hasResults = false,
                    speedHint = "", routeLabelAccent = false,
                    routeLabel = "优选线路：自动测速后选择最快线路（GitHub 直连 + 34 个镜像）"
                )
            }
            return
        }
        if (np.ok) {
            // Automatic speed test: GitHub direct + 34 mirrors, fastest wins.
            startSpeedTest(false)
        } else {
            cancelTestInternal()
            _state.update {
                it.copy(
                    testing = false, testedCount = 0, rows = defaultRows(),
                    selectedRoute = -1, selectedSpeed = -1.0, hasResults = false,
                    speedHint = "", progress = 0f, progressTone = Tone.INFO,
                    speedLabel = "",
                    routeLabel = "优选线路：自动测速后选择最快线路（GitHub 直连 + 34 个镜像）",
                    routeLabelAccent = false,
                    statusText = if (np.status == ParseStatus.INVALID) "链接无效，请修正后重试"
                    else "就绪：输入 GitHub 链接后会自动解析并测速",
                    statusTone = if (np.status == ParseStatus.INVALID) Tone.DANGER else Tone.NEUTRAL
                )
            }
        }
    }

    // ------------------------------------------------------------------
    // Speed test (always automatic: 35 routes, fastest selected)
    // ------------------------------------------------------------------
    private fun cancelTestInternal() {
        testRunId++
        currentTester?.cancel()
        currentTester = null
        speedJob?.cancel()
        speedJob = null
    }

    private fun startSpeedTest(forRetry: Boolean) {
        val s = _state.value
        if (s.downloading) return
        val url: String
        var retryName = ""
        if (forRetry) {
            val it = s.history.firstOrNull { it.id == pendingRetryId }
            if (it == null || it.status == HistStatus.COMPLETED) {
                exportAction = ExportAction.NONE
                pendingRetryId = 0
                testForRetry = false
                return
            }
            url = it.url
            retryName = it.filename
            testForRetry = true
        } else {
            if (!s.parsed.ok) return
            url = s.parsed.canonical
            testForRetry = false
        }
        cancelTestInternal()
        val token = ++testRunId
        testTargetUrl = url
        val tester = SpeedTester()
        currentTester = tester
        val order = defaultOrder()
        val testingText = if (forRetry) "正在自动测速，为重试选择最快线路（GitHub 直连 + 34 个镜像）…"
        else "正在自动测速：GitHub 直连 + 34 个镜像，完成后自动选择最快线路…"
        _state.update {
            it.copy(
                testing = true, testedCount = 0, rows = defaultRows(),
                selectedRoute = -1, selectedSpeed = -1.0, hasResults = false,
                speedHint = "", progress = 0f, progressTone = Tone.INFO,
                speedLabel = "并发 10 · 每个样本 512 KB（含直连）",
                routeLabel = "优选线路：正在自动测速…", routeLabelAccent = false,
                statusText = testingText, statusTone = Tone.INFO
            )
        }
        speedJob = viewModelScope.launch {
            try {
                val results = tester.run(url, order) { ord, res, finished ->
                    if (token != testRunId) return@run
                    updateTestingProgress(ord, res, finished)
                }
                if (token != testRunId) return@launch
                finishSpeedTest(results)
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                if (token != testRunId) return@launch
                exportAction = ExportAction.NONE
                pendingRetryId = 0
                testForRetry = false
                _state.update {
                    it.copy(
                        testing = false, hasResults = false, selectedRoute = -1, selectedSpeed = -1.0,
                        rows = defaultRows(), testedCount = 0, progress = 0f,
                        routeLabel = "优选线路：自动测速后选择最快线路（GitHub 直连 + 34 个镜像）",
                        routeLabelAccent = false,
                        statusText = "测速启动失败，请稍后重试", statusTone = Tone.DANGER
                    )
                }
            }
        }
        if (forRetry) {
            _state.update {
                it.copy(
                    statusText = "正在为“$retryName”自动测速，完成后将自动选择最快线路并继续下载…",
                    statusTone = Tone.INFO
                )
            }
        }
    }

    private fun updateTestingProgress(order: List<Int>, results: Array<SpeedResult>, finished: Int) {
        val capped = finished.coerceIn(0, Mirrors.ROUTE_COUNT)
        val rows = order.map { idx ->
            val r = results[idx]
            if (r.state == SpeedState.OK && r.speedMbps < 0) {
                RouteRow(idx, Mirrors.routeName(idx), SpeedState.OK, 0.0, r.latencyMs, r.note)
            } else {
                RouteRow(idx, Mirrors.routeName(idx), r.state, r.speedMbps, r.latencyMs, r.note)
            }
        }
        _state.update { st ->
            if (!st.testing) st else st.copy(
                rows = rows, testedCount = capped, progress = capped / Mirrors.ROUTE_COUNT.toFloat(),
                statusText = if (testForRetry)
                    "正在自动测速（为重试选择最快线路）… $capped / ${Mirrors.ROUTE_COUNT} 条线路已完成"
                else "正在自动测速… $capped / ${Mirrors.ROUTE_COUNT} 条线路已完成",
                statusTone = Tone.INFO
            )
        }
    }

    private fun finishSpeedTest(results: Array<SpeedResult>) {
        val ok = results.filter { it.state == SpeedState.OK }
            .sortedWith(compareByDescending<SpeedResult> { it.speedMbps }.thenBy { it.routeIndex })
        val bad = results.filter { it.state != SpeedState.OK }
            .sortedBy { it.routeIndex }
        val ordered = ok + bad

        val best = ok.firstOrNull()
        val bestRoute = best?.routeIndex ?: -1
        val bestSpeed = if (best != null) maxOf(best.speedMbps, 0.0) else -1.0
        val rows = ordered.mapIndexed { rank, r ->
            RouteRow(
                routeIndex = r.routeIndex,
                name = Mirrors.routeName(r.routeIndex),
                state = if (r.state == SpeedState.OK && r.speedMbps < 0) SpeedState.OK else r.state,
                speedMbps = r.speedMbps,
                latencyMs = r.latencyMs,
                note = r.note,
                isBest = rank == 0 && best != null
            )
        }
        val nok = ok.size

        val statusText: String
        val statusTone: Tone
        if (best != null) {
            statusText = "测速完成：$nok / ${Mirrors.ROUTE_COUNT} 条线路可用，已自动选择最快线路 ${Mirrors.routeName(bestRoute)}（${Format.speed(bestSpeed)}）"
            statusTone = Tone.SUCCESS
        } else {
            statusText = "测速完成：GitHub 直连与 34 个镜像均不可用，请检查网络、代理或稍后重试"
            statusTone = Tone.DANGER
        }

        val action = exportAction
        val retryId = pendingRetryId
        exportAction = ExportAction.NONE
        pendingRetryId = 0
        val wasRetry = testForRetry
        testForRetry = false

        _state.update {
            it.copy(
                testing = false, testedCount = Mirrors.ROUTE_COUNT, rows = rows,
                selectedRoute = bestRoute, selectedSpeed = bestSpeed, hasResults = true,
                speedHint = "$nok / ${Mirrors.ROUTE_COUNT} 可用 · 样本 512 KB（含直连）",
                progress = 1f, progressTone = if (best != null) Tone.INFO else Tone.DANGER,
                routeLabel = when {
                    best != null -> "优选线路：${Mirrors.routeName(bestRoute)}（${Format.speed(bestSpeed)}）"
                    else -> "优选线路：暂无可用线路"
                },
                routeLabelAccent = best != null,
                statusText = statusText, statusTone = statusTone
            )
        }

        if (action == ExportAction.NEW_DOWNLOAD) {
            val st = _state.value
            if (nok > 0 && st.parsed.ok && testTargetUrl == st.parsed.canonical) {
                onDownloadClicked() // starts immediately with the auto-selected route
            } else if (nok <= 0) {
                _state.update {
                    it.copy(
                        statusText = "自动测速未找到可用线路，无法开始下载：请检查网络后重新测速",
                        statusTone = Tone.DANGER
                    )
                }
            } else if (!st.downloading) {
                _state.update { it.copy(statusText = "自动测速完成，但链接已变化，请重新解析后再下载", statusTone = Tone.NEUTRAL) }
            }
        } else if (action == ExportAction.RETRY) {
            if (nok > 0 && retryId > 0 && _state.value.history.any { it.id == retryId }) {
                startDownloadForItem(retryId, bestRoute, _state.value.threads)
            } else if (nok <= 0) {
                updateHistoryItem(retryId) { it.copy(error = "自动测速失败：直连与 34 个镜像均不可用") }
                _state.update {
                    it.copy(
                        statusText = "自动测速失败：GitHub 直连与 34 个镜像均不可用，无法重试下载",
                        statusTone = Tone.DANGER
                    )
                }
            }
        } else if (!wasRetry && _state.value.parsed.status == ParseStatus.EMPTY) {
            // Results were for a retry that the user aborted; nothing else to do.
        }
    }

    fun onTestButtonClicked() {
        val s = _state.value
        if (s.testing) {
            // User cancelled the test.
            cancelTestInternal()
            exportAction = ExportAction.NONE
            pendingRetryId = 0
            val wasRetry = testForRetry
            testForRetry = false
            val parsed = s.parsed
            _state.update {
                it.copy(
                    testing = false, testedCount = 0, rows = defaultRows(),
                    selectedRoute = -1, selectedSpeed = -1.0, hasResults = false,
                    speedHint = "", progress = 0f, progressTone = Tone.INFO, speedLabel = "",
                    routeLabel = "优选线路：自动测速后选择最快线路（GitHub 直连 + 34 个镜像）",
                    routeLabelAccent = false,
                    statusText = when {
                        wasRetry -> "已取消测速；选中历史记录点击“重试下载”可重新自动测速并继续"
                        parsed.ok -> "已取消测速；点击“下载”会自动重新测速并选择最快线路"
                        parsed.status == ParseStatus.INVALID -> "链接无效，请修正后重试"
                        else -> "就绪：输入 GitHub 链接后会自动解析并测速"
                    },
                    statusTone = if (parsed.status == ParseStatus.INVALID && !wasRetry) Tone.DANGER else Tone.NEUTRAL
                )
            }
            return
        }
        if (s.downloading) return
        exportAction = ExportAction.NONE
        pendingRetryId = 0
        testForRetry = false
        startSpeedTest(false)
    }

    // ------------------------------------------------------------------
    // Download
    // ------------------------------------------------------------------
    fun onDownloadClicked() {
        val s = _state.value
        if (s.downloading || s.testing) return
        if (s.parsed.status == ParseStatus.INVALID) {
            _state.update { it.copy(statusText = "链接无效，请修正后重试", statusTone = Tone.DANGER) }
            return
        }
        if (!s.parsed.ok) {
            _state.update { it.copy(statusText = "请先输入 GitHub 链接", statusTone = Tone.NEUTRAL) }
            return
        }
        if (!s.hasResults || s.selectedRoute < 0) {
            // No valid auto-selected route yet: run the speed test, then download automatically.
            exportAction = ExportAction.NEW_DOWNLOAD
            pendingRetryId = 0
            testForRetry = false
            startSpeedTest(false)
            if (_state.value.testing) {
                _state.update {
                    it.copy(
                        statusText = "正在自动测速，完成后将自动开始下载（GitHub 直连 + 34 个镜像中选择最快线路）…",
                        statusTone = Tone.INFO
                    )
                }
            }
            return
        }
        startDownloadForNewLink()
    }

    private fun startDownloadForNewLink() {
        val s = _state.value
        val parsed = s.parsed
        val route = s.selectedRoute
        if (!parsed.ok || route !in 0 until Mirrors.ROUTE_COUNT) return
        val threads = s.threads

        // If an incomplete record for this exact URL already owns resumable partial data, continue it.
        var id = 0
        val existing = s.history.lastOrNull {
            it.status != HistStatus.COMPLETED && it.url == parsed.canonical &&
                DownloadTask.partialExistsForPath(it.path, parsed.canonical)
        }
        if (existing != null) {
            id = existing.id
        } else {
            val dir = downloadDir
            val finalFile = DownloadTask.chooseFinalPath(dir, parsed.filename, parsed.canonical)
            val item = HistoryItem(
                id = nextHistoryId(),
                url = parsed.canonical,
                filename = finalFile.name,
                path = finalFile.path,
                routeName = Mirrors.routeName(route),
                size = 0,
                downloaded = 0,
                status = HistStatus.DOWNLOADING,
                timeMs = System.currentTimeMillis(),
                threads = threads
            )
            _state.update { it.copy(history = it.history + item) }
            historyStore.save(_state.value.history)
            id = item.id
        }
        startDownloadForItem(id, route, threads)
    }

    private fun startDownloadForItem(id: Int, routeIndex: Int, threads: Int): Boolean {
        val item = _state.value.history.firstOrNull { it.id == id } ?: return false
        val route = routeIndex.coerceIn(0, Mirrors.ROUTE_COUNT - 1)
        val th = threads.coerceIn(1, 16)
        val startedMs = System.currentTimeMillis()
        updateHistoryItem(id) {
            it.copy(
                routeName = Mirrors.routeName(route), threads = th,
                status = HistStatus.DOWNLOADING, error = "", timeMs = startedMs
            )
        }
        val task = DownloadTask(id, item.url, route, item.path, th)
        currentTask = task
        dlStartMs = startedMs
        _state.update {
            it.copy(
                downloading = true, activeHistoryId = id, selectedTab = 1,
                progress = 0f, progressTone = Tone.INFO,
                speedLabel = "0% · 正在连接…",
                statusText = "正在通过优选线路 ${Mirrors.routeName(route)} 连接并解析文件信息…",
                statusTone = Tone.INFO
            )
        }

        progressJob?.cancel()
        progressJob = viewModelScope.launch {
            var lastNanos = System.nanoTime()
            var lastDone = 0L
            var smoothBps = 0.0
            var lastSave = System.currentTimeMillis()
            while (isActive) {
                delay(250)
                val snap = task.snapshot()
                val nowNanos = System.nanoTime()
                val dt = (nowNanos - lastNanos) / 1e9
                val doneNow = snap.done
                if (dt > 0.0) {
                    val inst = if (doneNow >= lastDone) (doneNow - lastDone) / dt else 0.0
                    smoothBps = if (smoothBps <= 0.0) inst else smoothBps * 0.65 + inst * 0.35
                }
                lastNanos = nowNanos
                lastDone = doneNow
                val total = snap.total
                val pct = Format.percent(doneNow, total)
                val speedLabel = if (total > 0) {
                    val etaSec = if (smoothBps > 1.0 && total > doneNow) {
                        ((total - doneNow) / smoothBps + 0.5).toLong()
                    } else 360000L
                    "$pct% · ${Format.size(doneNow)} / ${Format.size(total)} · ${Format.sizeDec(smoothBps)}/s · 剩余 ${Format.duration(etaSec)}"
                } else {
                    if (task.canceled) "正在取消…" else "0% · 正在连接…"
                }
                val statusLine = snap.status.ifEmpty { _state.value.statusText }
                _state.update { st ->
                    if (!st.downloading || st.activeHistoryId != id) st else st.copy(
                        progress = if (total > 0) (doneNow.toFloat() / total.toFloat()).coerceIn(0f, 1f) else 0f,
                        progressTone = Tone.INFO,
                        speedLabel = speedLabel,
                        statusText = statusLine,
                        statusTone = Tone.INFO
                    )
                }
                // Keep the active history row's size/progress fresh.
                val nowMs = System.currentTimeMillis()
                val saveNow = nowMs - lastSave >= 1200
                val updated = _state.value.history.map { h ->
                    if (h.id == id) h.copy(
                        size = if (total > 0) total else h.size,
                        downloaded = doneNow
                    ) else h
                }
                _state.update { it.copy(history = updated) }
                if (saveNow) {
                    historyStore.save(updated)
                    lastSave = nowMs
                }
            }
        }

        downloadJob = viewModelScope.launch(Dispatchers.IO) {
            val outcome = try {
                task.execute()
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                task.cancel()
                DownloadOutcome(
                    DownloadStatus.FAILED, task.total, task.done,
                    error = e.message ?: "下载失败，请重试", finalPath = task.finalPath
                )
            }
            progressJob?.cancel()
            progressJob = null
            finishDownload(id, task, outcome)
        }
        return true
    }

    private fun finishDownload(id: Int, task: DownloadTask, outcome: DownloadOutcome) {
        val s = _state.value
        if (!s.downloading || s.activeHistoryId != id) return
        val endMs = System.currentTimeMillis()
        val secs = ((endMs - dlStartMs).coerceAtLeast(0)) / 1000.0
        currentTask = null
        downloadJob = null

        val item = s.history.firstOrNull { it.id == id }
        val filename = item?.filename ?: File(task.finalPath).name
        val total = outcome.total
        val done = if (outcome.status == DownloadStatus.OK) total else outcome.done

        val newStatus: HistStatus
        val errText: String
        val statusText: String
        val statusTone: Tone
        val speedLabel: String
        val progress: Float
        val progressTone: Tone
        when (outcome.status) {
            DownloadStatus.OK -> {
                newStatus = HistStatus.COMPLETED
                errText = ""
                statusText = "下载完成：$filename（${Format.size(total)}，用时 ${String.format(java.util.Locale.US, "%.1f", secs)} 秒）"
                statusTone = Tone.SUCCESS
                speedLabel = "100% · 已保存到 download 目录"
                progress = 1f
                progressTone = Tone.SUCCESS
            }
            DownloadStatus.CANCELED -> {
                newStatus = HistStatus.CANCELED
                errText = "已取消，点击“重试下载”继续"
                statusText = "已取消，已保存进度；点击“重试下载”可继续（断点续传）"
                statusTone = Tone.NEUTRAL
                val pct = Format.percent(done, total)
                speedLabel = if (total > 0) "$pct% · 可断点续传" else "已取消"
                progress = if (total > 0) (done.toFloat() / total.toFloat()).coerceIn(0f, 1f) else 0f
                progressTone = Tone.INFO
            }
            else -> {
                newStatus = HistStatus.FAILED
                errText = outcome.error.ifEmpty { "下载失败，请重试" }
                statusText = "下载失败：$errText"
                statusTone = Tone.DANGER
                val pct = Format.percent(done, total)
                speedLabel = if (total > 0) "$pct% · 进度已保留" else "下载失败"
                progress = if (total > 0) (done.toFloat() / total.toFloat()).coerceIn(0f, 1f) else 0f
                progressTone = Tone.DANGER
            }
        }

        val updated = _state.value.history.map { h ->
            if (h.id == id) h.copy(
                size = total, downloaded = done, status = newStatus,
                timeMs = System.currentTimeMillis(), error = errText
            ) else h
        }
        historyStore.save(updated)
        _state.update {
            it.copy(
                downloading = false, activeHistoryId = 0, history = updated,
                progress = progress, progressTone = progressTone,
                speedLabel = speedLabel, statusText = statusText, statusTone = statusTone
            )
        }
        if (outcome.status == DownloadStatus.OK) postMessage("下载完成：$filename")
    }

    fun onCancelDownloadClicked() {
        val s = _state.value
        val task = currentTask
        if (s.downloading && task != null && !task.canceled) {
            task.cancel()
            _state.update { it.copy(statusText = "正在取消并保存进度…", statusTone = Tone.INFO) }
        }
    }

    // ------------------------------------------------------------------
    // History actions
    // ------------------------------------------------------------------
    fun selectTab(tab: Int) {
        _state.update { it.copy(selectedTab = tab.coerceIn(0, 1)) }
    }

    fun onRetryHistory(id: Int) {
        val s = _state.value
        if (s.downloading || s.testing) return
        val it = s.history.firstOrNull { it.id == id } ?: return
        if (it.status == HistStatus.COMPLETED) return
        // Reuse auto-test results if they were computed for this exact URL.
        if (s.hasResults && s.selectedRoute >= 0 && testTargetUrl == it.url) {
            startDownloadForItem(id, s.selectedRoute, s.threads)
            return
        }
        // Otherwise auto speed test (direct + 34 mirrors) and resume automatically.
        pendingRetryId = id
        exportAction = ExportAction.RETRY
        startSpeedTest(true)
    }

    fun onDeleteHistory(id: Int) {
        val s = _state.value
        if (s.downloading && s.activeHistoryId == id) {
            postMessage("正在下载中，无法删除该记录")
            return
        }
        val it = s.history.firstOrNull { it.id == id } ?: return
        if (it.status != HistStatus.COMPLETED) {
            runCatching { File(it.path + ".ghdl.part").delete() }
            runCatching { File(it.path + ".ghdl.meta").delete() }
        }
        val remaining = s.history.filterNot { r -> r.id == id }
        historyStore.save(remaining)
        if (pendingRetryId == id) {
            pendingRetryId = 0
            exportAction = ExportAction.NONE
        }
        _state.update {
            it.copy(
                history = remaining,
                statusText = "已删除记录（已完成的文件不会被删除）", statusTone = Tone.NEUTRAL
            )
        }
    }

    fun onThreadsChange(n: Int) {
        if (_state.value.downloading) return
        val v = n.coerceIn(1, 16)
        prefs.edit().putInt("threads", v).apply()
        _state.update { it.copy(threads = v) }
    }

    fun postMessage(text: String) {
        _state.update { it.copy(toast = ToastMsg(toastSeq.incrementAndGet(), text)) }
    }

    fun consumeToast(id: Long) {
        _state.update { if (it.toast?.id == id) it.copy(toast = null) else it }
    }

    private fun nextHistoryId(): Int {
        val max = _state.value.history.maxOfOrNull { it.id } ?: 0
        return max + 1
    }

    private fun updateHistoryItem(id: Int, transform: (HistoryItem) -> HistoryItem) {
        val updated = _state.value.history.map { if (it.id == id) transform(it) else it }
        _state.update { it.copy(history = updated) }
        historyStore.save(updated)
    }

    // ------------------------------------------------------------------
    // Open / share / copy link
    // ------------------------------------------------------------------
    private fun uriFor(item: HistoryItem): Uri? {
        val f = File(item.path)
        if (!f.exists()) return null
        return try {
            FileProvider.getUriForFile(getApplication(), "${getApplication<Application>().packageName}.fileprovider", f)
        } catch (e: Exception) {
            null
        }
    }

    fun mimeOf(filename: String): String {
        val ext = filename.substringAfterLast('.', "").lowercase()
        return when (ext) {
            "apk" -> "application/vnd.android.package-archive"
            "zip" -> "application/zip"
            "apks", "xapk" -> "application/octet-stream"
            "txt", "md", "json", "xml", "csv", "log" -> "text/plain"
            "jpg", "jpeg" -> "image/jpeg"
            "png" -> "image/png"
            "gif" -> "image/gif"
            "webp" -> "image/webp"
            "pdf" -> "application/pdf"
            "mp4" -> "video/mp4"
            "mp3" -> "audio/mpeg"
            "exe", "msi", "bin", "gz", "tar", "7z", "rar", "deb", "rpm" -> "application/octet-stream"
            else -> "*/*"
        }
    }

    fun buildOpenIntent(item: HistoryItem): Intent? {
        if (item.status != HistStatus.COMPLETED) return null
        if (!File(item.path).exists()) {
            postMessage("文件不存在，可能已被移动或删除")
            return null
        }
        val uri = uriFor(item) ?: run {
            postMessage("无法访问该文件")
            return null
        }
        return Intent(Intent.ACTION_VIEW).apply {
            setDataAndType(uri, mimeOf(item.filename))
            addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_ACTIVITY_NEW_TASK)
        }
    }

    fun buildShareIntent(item: HistoryItem): Intent? {
        if (item.status != HistStatus.COMPLETED) return null
        if (!File(item.path).exists()) {
            postMessage("文件不存在，无法分享")
            return null
        }
        val uri = uriFor(item) ?: run {
            postMessage("无法访问该文件")
            return null
        }
        val send = Intent(Intent.ACTION_SEND).apply {
            type = mimeOf(item.filename)
            putExtra(Intent.EXTRA_STREAM, uri)
            putExtra(Intent.EXTRA_SUBJECT, item.filename)
            addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
            clipData = ClipData.newRawUri(item.filename, uri)
        }
        return Intent.createChooser(send, "分享文件").apply {
            addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
            addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
        }
    }

    fun copyLink(item: HistoryItem) {
        val cm = getApplication<Application>().getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager
        if (cm == null) {
            postMessage("无法访问剪贴板")
            return
        }
        try {
            cm.setPrimaryClip(ClipData.newPlainText("GitHub 链接", item.url))
            postMessage("已复制 GitHub 原始链接")
        } catch (e: Exception) {
            postMessage("无法访问剪贴板")
        }
    }
}
