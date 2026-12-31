package com.ghproxy.downloader.ui

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.ArrowDropDown
import androidx.compose.material.icons.rounded.Bolt
import androidx.compose.material.icons.rounded.Check
import androidx.compose.material.icons.rounded.Close
import androidx.compose.material.icons.rounded.ContentCopy
import androidx.compose.material.icons.rounded.ContentPaste
import androidx.compose.material.icons.rounded.Delete
import androidx.compose.material.icons.rounded.Download
import androidx.compose.material.icons.rounded.FolderOpen
import androidx.compose.material.icons.automirrored.rounded.InsertDriveFile
import androidx.compose.material.icons.rounded.Refresh
import androidx.compose.material.icons.rounded.Share
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.FilledTonalButton
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Scaffold
import androidx.compose.material3.SnackbarDuration
import androidx.compose.material3.SnackbarHost
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.Tab
import androidx.compose.material3.TabRow
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalClipboardManager
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.ghproxy.downloader.AppViewModel
import com.ghproxy.downloader.RouteRow
import com.ghproxy.downloader.Tone
import com.ghproxy.downloader.UiState
import com.ghproxy.downloader.core.Format
import com.ghproxy.downloader.core.ParseStatus
import com.ghproxy.downloader.core.SpeedState
import com.ghproxy.downloader.data.HistStatus
import com.ghproxy.downloader.data.HistoryItem

@Composable
private fun toneColor(tone: Tone): Color = when (tone) {
    Tone.INFO -> MaterialTheme.colorScheme.primary
    Tone.SUCCESS -> successColor
    Tone.DANGER -> MaterialTheme.colorScheme.error
    Tone.NEUTRAL -> MaterialTheme.colorScheme.onSurface
}

@Composable
fun HomeScreen(vm: AppViewModel) {
    val state by vm.state.collectAsState()
    val context = LocalContext.current
    val snackbarHostState = remember { SnackbarHostState() }
    var deleteTarget by remember { mutableStateOf<HistoryItem?>(null) }

    LaunchedEffect(state.toast?.id) {
        val t = state.toast ?: return@LaunchedEffect
        snackbarHostState.showSnackbar(t.text, duration = SnackbarDuration.Short)
        vm.consumeToast(t.id)
    }

    Scaffold(
        containerColor = MaterialTheme.colorScheme.background,
        snackbarHost = { SnackbarHost(snackbarHostState) },
        contentWindowInsets = WindowInsets.safeDrawing
    ) { inner ->
        LazyColumn(
            modifier = Modifier
                .fillMaxSize()
                .padding(inner)
                .imePadding(),
            contentPadding = PaddingValues(start = 16.dp, end = 16.dp, top = 4.dp, bottom = 28.dp),
            verticalArrangement = Arrangement.spacedBy(10.dp)
        ) {
            item(key = "header") { Header() }
            item(key = "link") { LinkCard(state, vm) }
            item(key = "status") { StatusCard(state, vm) }
            item(key = "tabs") { TabsRow(state, vm) }

            if (state.selectedTab == 0) {
                item(key = "speedhint") {
                    Text(
                        "GitHub 直连 + 34 个内置镜像 · 自动测速并选择最快线路（首行高亮）",
                        style = MaterialTheme.typography.labelSmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        modifier = Modifier.padding(horizontal = 4.dp, vertical = 2.dp)
                    )
                }
                items(state.rows, key = { "route-${it.routeIndex}" }) { row ->
                    RouteCard(row)
                }
            } else {
                val hist = state.history.asReversed()
                if (hist.isEmpty()) {
                    item(key = "empty") { EmptyHistory() }
                } else {
                    item(key = "histhint") {
                        Text(
                            "共 ${hist.size} 条记录 · 最新在最上方",
                            style = MaterialTheme.typography.labelSmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            modifier = Modifier.padding(horizontal = 4.dp, vertical = 2.dp)
                        )
                    }
                    items(hist, key = { "hist-${it.id}" }) { item ->
                        HistoryCard(
                            item = item,
                            state = state,
                            vm = vm,
                            onDeleteRequest = { deleteTarget = it },
                            onOpen = { target ->
                                val intent = vm.buildOpenIntent(target)
                                if (intent != null) {
                                    try {
                                        context.startActivity(intent)
                                    } catch (e: Exception) {
                                        vm.postMessage("无法用默认程序打开该文件（可能没有关联的应用）")
                                    }
                                }
                            },
                            onShare = { target ->
                                val intent = vm.buildShareIntent(target)
                                if (intent != null) {
                                    try {
                                        context.startActivity(intent)
                                    } catch (e: Exception) {
                                        vm.postMessage("无法分享该文件")
                                    }
                                }
                            }
                        )
                    }
                }
            }
        }
    }

    deleteTarget?.let { target ->
        AlertDialog(
            onDismissRequest = { deleteTarget = null },
            title = { Text("删除记录") },
            text = {
                Text("确定删除这条下载记录吗？\n\n${target.filename}\n\n未完成的临时文件会一并删除；已经下载完成的文件不会被删除。")
            },
            confirmButton = {
                TextButton(onClick = {
                    vm.onDeleteHistory(target.id)
                    deleteTarget = null
                }) {
                    Text("删除", color = MaterialTheme.colorScheme.error)
                }
            },
            dismissButton = {
                TextButton(onClick = { deleteTarget = null }) { Text("取消") }
            }
        )
    }
}

@Composable
private fun Header() {
    val cs = MaterialTheme.colorScheme
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(top = 8.dp, bottom = 2.dp),
        verticalAlignment = Alignment.CenterVertically
    ) {
        Box(
            modifier = Modifier
                .size(44.dp)
                .clip(RoundedCornerShape(12.dp))
                .background(cs.primary),
            contentAlignment = Alignment.Center
        ) {
            Icon(Icons.Rounded.Download, contentDescription = null, tint = cs.onPrimary, modifier = Modifier.size(26.dp))
        }
        Spacer(Modifier.width(12.dp))
        Column {
            Text("GitHub 加速下载器", style = MaterialTheme.typography.headlineSmall, color = cs.onSurface)
            Text(
                "自动解析 GitHub 链接 · 直连 + 34 个镜像自动测速选优 · 多线程断点续传",
                style = MaterialTheme.typography.bodySmall,
                color = cs.onSurfaceVariant,
                maxLines = 2,
                overflow = TextOverflow.Ellipsis
            )
        }
    }
}

@Composable
private fun LinkCard(state: UiState, vm: AppViewModel) {
    val cs = MaterialTheme.colorScheme
    val clipboard = LocalClipboardManager.current
    val focus = LocalFocusManager.current
    Card(
        colors = CardDefaults.cardColors(containerColor = cs.surface),
        shape = MaterialTheme.shapes.large,
        border = BorderStroke(1.dp, cs.outlineVariant),
        elevation = CardDefaults.cardElevation(defaultElevation = 0.dp)
    ) {
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(10.dp)
        ) {
            Text("GitHub 链接", style = MaterialTheme.typography.titleSmall, color = cs.onSurface)
            OutlinedTextField(
                value = state.linkInput,
                onValueChange = vm::onLinkInputChange,
                modifier = Modifier.fillMaxWidth(),
                placeholder = {
                    Text(
                        "https://github.com/owner/repo/releases/download/...",
                        maxLines = 1,
                        fontSize = 13.sp,
                        color = cs.onSurfaceVariant.copy(alpha = 0.65f)
                    )
                },
                singleLine = true,
                shape = RoundedCornerShape(12.dp),
                textStyle = MaterialTheme.typography.bodyMedium,
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Uri, imeAction = ImeAction.Done),
                keyboardActions = KeyboardActions(onDone = { focus.clearFocus() }),
                trailingIcon = {
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        IconButton(
                            onClick = {
                                val text = try {
                                    clipboard.getText()?.text?.trim().orEmpty()
                                } catch (e: Exception) {
                                    ""
                                }
                                if (text.isEmpty()) vm.postMessage("剪贴板为空") else vm.onLinkInputChange(text)
                            },
                            modifier = Modifier.size(40.dp)
                        ) {
                            Icon(
                                Icons.Rounded.ContentPaste, contentDescription = "粘贴",
                                tint = cs.primary, modifier = Modifier.size(20.dp)
                            )
                        }
                        if (state.linkInput.isNotEmpty()) {
                            IconButton(onClick = vm::clearLink, modifier = Modifier.size(40.dp)) {
                                Icon(
                                    Icons.Rounded.Close, contentDescription = "清空",
                                    tint = cs.onSurfaceVariant, modifier = Modifier.size(20.dp)
                                )
                            }
                        }
                    }
                }
            )
            Text(
                state.parseLabel,
                style = MaterialTheme.typography.bodySmall,
                color = when (state.parsed.status) {
                    ParseStatus.OK -> successColor
                    ParseStatus.INVALID -> cs.error
                    ParseStatus.EMPTY -> cs.onSurfaceVariant
                },
                maxLines = 2,
                overflow = TextOverflow.Ellipsis
            )
            Row(verticalAlignment = Alignment.CenterVertically) {
                ThreadsDropdown(state.threads, enabled = !state.downloading, onSelect = vm::onThreadsChange)
                Spacer(Modifier.width(10.dp))
                Text(
                    state.routeLabel,
                    style = MaterialTheme.typography.bodySmall,
                    color = if (state.routeLabelAccent) cs.primary else cs.onSurfaceVariant,
                    fontWeight = if (state.routeLabelAccent) FontWeight.SemiBold else FontWeight.Normal,
                    modifier = Modifier.weight(1f)
                )
            }
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(8.dp, Alignment.End),
                verticalAlignment = Alignment.CenterVertically
            ) {
                OutlinedButton(
                    onClick = vm::onTestButtonClicked,
                    enabled = !state.downloading && (state.testing || state.parsed.ok),
                    shape = RoundedCornerShape(12.dp),
                    contentPadding = PaddingValues(horizontal = 14.dp, vertical = 0.dp),
                    modifier = Modifier.height(42.dp)
                ) {
                    Icon(
                        if (state.testing) Icons.Rounded.Close else Icons.Rounded.Bolt,
                        contentDescription = null, modifier = Modifier.size(18.dp)
                    )
                    Spacer(Modifier.width(4.dp))
                    Text(
                        if (state.testing) "取消测速" else if (state.hasResults) "重新测速" else "开始测速",
                        fontSize = 13.sp, maxLines = 1
                    )
                }
                Button(
                    onClick = vm::onDownloadClicked,
                    enabled = state.parsed.ok && !state.downloading && !state.testing,
                    shape = RoundedCornerShape(12.dp),
                    contentPadding = PaddingValues(horizontal = 20.dp, vertical = 0.dp),
                    modifier = Modifier.height(42.dp)
                ) {
                    Icon(Icons.Rounded.Download, contentDescription = null, modifier = Modifier.size(18.dp))
                    Spacer(Modifier.width(6.dp))
                    Text("下载", fontSize = 14.sp, fontWeight = FontWeight.SemiBold)
                }
            }
        }
    }
}

@Composable
private fun ThreadsDropdown(threads: Int, enabled: Boolean, onSelect: (Int) -> Unit) {
    var expanded by remember { mutableStateOf(false) }
    val options = listOf(1, 2, 4, 6, 8, 12, 16)
    Box {
        OutlinedButton(
            onClick = { expanded = true },
            enabled = enabled,
            shape = RoundedCornerShape(10.dp),
            contentPadding = PaddingValues(start = 10.dp, end = 4.dp, top = 0.dp, bottom = 0.dp),
            modifier = Modifier.height(34.dp)
        ) {
            Text("$threads 线程", fontSize = 12.sp, maxLines = 1)
            Icon(Icons.Rounded.ArrowDropDown, contentDescription = null, modifier = Modifier.size(18.dp))
        }
        DropdownMenu(expanded = expanded, onDismissRequest = { expanded = false }) {
            options.forEach { n ->
                DropdownMenuItem(
                    text = { Text("$n 线程", fontSize = 13.sp) },
                    onClick = {
                        expanded = false
                        onSelect(n)
                    },
                    leadingIcon = if (n == threads) {
                        {
                            Icon(
                                Icons.Rounded.Check, contentDescription = null,
                                modifier = Modifier.size(16.dp), tint = MaterialTheme.colorScheme.primary
                            )
                        }
                    } else null
                )
            }
        }
    }
}

@Composable
private fun StatusCard(state: UiState, vm: AppViewModel) {
    val cs = MaterialTheme.colorScheme
    Card(
        colors = CardDefaults.cardColors(containerColor = cs.surface),
        shape = MaterialTheme.shapes.large,
        border = BorderStroke(1.dp, cs.outlineVariant),
        elevation = CardDefaults.cardElevation(defaultElevation = 0.dp)
    ) {
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 16.dp, vertical = 14.dp),
            verticalArrangement = Arrangement.spacedBy(10.dp)
        ) {
            Row(verticalAlignment = Alignment.Top) {
                Text(
                    state.statusText,
                    style = MaterialTheme.typography.titleSmall,
                    color = toneColor(state.statusTone),
                    modifier = Modifier.weight(1f),
                    maxLines = 6,
                    overflow = TextOverflow.Ellipsis
                )
                if (state.speedHint.isNotEmpty()) {
                    Spacer(Modifier.width(8.dp))
                    Text(
                        state.speedHint,
                        style = MaterialTheme.typography.labelSmall,
                        color = cs.onSurfaceVariant,
                        modifier = Modifier.padding(top = 2.dp)
                    )
                }
            }
            Row(verticalAlignment = Alignment.CenterVertically) {
                LinearProgressIndicator(
                    progress = { state.progress.coerceIn(0f, 1f) },
                    modifier = Modifier
                        .weight(1f)
                        .height(8.dp)
                        .clip(RoundedCornerShape(4.dp)),
                    color = toneColor(state.progressTone),
                    trackColor = cs.surfaceVariant
                )
                if (state.downloading) {
                    Spacer(Modifier.width(10.dp))
                    OutlinedButton(
                        onClick = vm::onCancelDownloadClicked,
                        contentPadding = PaddingValues(horizontal = 12.dp, vertical = 0.dp),
                        modifier = Modifier.height(32.dp),
                        shape = RoundedCornerShape(10.dp)
                    ) {
                        Text("取消", fontSize = 12.sp, maxLines = 1)
                    }
                }
            }
            if (state.speedLabel.isNotEmpty()) {
                Text(
                    state.speedLabel,
                    style = MaterialTheme.typography.labelSmall,
                    color = cs.onSurfaceVariant,
                    modifier = Modifier.fillMaxWidth(),
                    textAlign = TextAlign.End
                )
            }
        }
    }
}

@Composable
private fun TabsRow(state: UiState, vm: AppViewModel) {
    val cs = MaterialTheme.colorScheme
    TabRow(
        selectedTabIndex = state.selectedTab,
        containerColor = Color.Transparent,
        divider = {},
        modifier = Modifier.fillMaxWidth()
    ) {
        val titles = listOf("线路测速", "下载历史")
        titles.forEachIndexed { idx, title ->
            val selected = state.selectedTab == idx
            Tab(
                selected = selected,
                onClick = { vm.selectTab(idx) },
                modifier = Modifier.height(42.dp),
                selectedContentColor = cs.primary,
                unselectedContentColor = cs.onSurfaceVariant,
                text = {
                    Text(
                        title,
                        fontSize = 14.sp,
                        fontWeight = if (selected) FontWeight.SemiBold else FontWeight.Normal,
                        maxLines = 1
                    )
                }
            )
        }
    }
}

@Composable
private fun StatusPill(text: String, color: Color, container: Color) {
    Box(
        modifier = Modifier
            .clip(RoundedCornerShape(50))
            .background(container)
            .padding(horizontal = 8.dp, vertical = 2.dp)
    ) {
        Text(text, style = MaterialTheme.typography.labelSmall, color = color, maxLines = 1)
    }
}

@Composable
private fun RouteCard(row: RouteRow) {
    val cs = MaterialTheme.colorScheme
    val container = if (row.isBest) cs.primaryContainer else cs.surface
    val border = if (row.isBest) cs.primary else cs.outlineVariant
    val statusColor = when (row.state) {
        SpeedState.OK -> successColor
        SpeedState.TESTING -> cs.primary
        SpeedState.FAILED -> cs.error
        else -> cs.onSurfaceVariant
    }
    val pillBg = when (row.state) {
        SpeedState.OK -> successColor.copy(alpha = 0.14f)
        SpeedState.TESTING -> cs.primary.copy(alpha = 0.12f)
        SpeedState.FAILED -> cs.error.copy(alpha = 0.12f)
        else -> cs.surfaceVariant
    }
    val muted = if (row.isBest) cs.onPrimaryContainer.copy(alpha = 0.82f) else cs.onSurfaceVariant
    Card(
        colors = CardDefaults.cardColors(containerColor = container),
        shape = RoundedCornerShape(14.dp),
        border = BorderStroke(if (row.isBest) 1.5.dp else 1.dp, border),
        elevation = CardDefaults.cardElevation(defaultElevation = 0.dp),
        modifier = Modifier.fillMaxWidth()
    ) {
        Column(
            modifier = Modifier.padding(horizontal = 14.dp, vertical = 9.dp),
            verticalArrangement = Arrangement.spacedBy(3.dp)
        ) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                if (row.isBest) {
                    Box(
                        modifier = Modifier
                            .clip(RoundedCornerShape(50))
                            .background(cs.primary)
                            .padding(horizontal = 7.dp, vertical = 2.dp)
                    ) {
                        Text("最快", style = MaterialTheme.typography.labelSmall, color = cs.onPrimary, maxLines = 1)
                    }
                    Spacer(Modifier.width(6.dp))
                }
                Text(
                    row.name,
                    style = MaterialTheme.typography.titleSmall,
                    color = if (row.isBest) cs.onPrimaryContainer else cs.onSurface,
                    fontWeight = if (row.isBest) FontWeight.Bold else FontWeight.SemiBold,
                    modifier = Modifier.weight(1f),
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
                Text(
                    row.speedText,
                    style = MaterialTheme.typography.titleSmall,
                    color = if (row.isBest) cs.onPrimaryContainer else if (row.state == SpeedState.OK) cs.onSurface else cs.onSurfaceVariant,
                    fontWeight = FontWeight.Bold,
                    maxLines = 1
                )
                Spacer(Modifier.width(8.dp))
                StatusPill(row.statusText, statusColor, pillBg)
            }
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(
                    row.note,
                    style = MaterialTheme.typography.bodySmall,
                    color = muted,
                    modifier = Modifier.weight(1f),
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
                Text(row.latencyText, style = MaterialTheme.typography.labelSmall, color = muted, maxLines = 1)
            }
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun HistoryCard(
    item: HistoryItem,
    state: UiState,
    vm: AppViewModel,
    onDeleteRequest: (HistoryItem) -> Unit,
    onOpen: (HistoryItem) -> Unit,
    onShare: (HistoryItem) -> Unit
) {
    val cs = MaterialTheme.colorScheme
    val statusColor = when (item.status) {
        HistStatus.COMPLETED -> successColor
        HistStatus.FAILED -> cs.error
        HistStatus.DOWNLOADING -> cs.primary
        else -> cs.onSurfaceVariant
    }
    val isActive = state.downloading && state.activeHistoryId == item.id
    Card(
        colors = CardDefaults.cardColors(containerColor = cs.surface),
        shape = RoundedCornerShape(16.dp),
        border = BorderStroke(if (isActive) 1.5.dp else 1.dp, if (isActive) cs.primary else cs.outlineVariant),
        elevation = CardDefaults.cardElevation(defaultElevation = 0.dp),
        modifier = Modifier.fillMaxWidth()
    ) {
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .padding(14.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            Row(verticalAlignment = Alignment.Top) {
                Box(
                    modifier = Modifier
                        .size(38.dp)
                        .clip(RoundedCornerShape(10.dp))
                        .background(cs.primaryContainer),
                    contentAlignment = Alignment.Center
                ) {
                    Icon(
                        Icons.AutoMirrored.Rounded.InsertDriveFile, contentDescription = null,
                        tint = cs.onPrimaryContainer, modifier = Modifier.size(20.dp)
                    )
                }
                Spacer(Modifier.width(10.dp))
                Column(
                    modifier = Modifier.weight(1f),
                    verticalArrangement = Arrangement.spacedBy(2.dp)
                ) {
                    Text(
                        item.filename,
                        style = MaterialTheme.typography.titleSmall,
                        color = cs.onSurface,
                        maxLines = 2,
                        overflow = TextOverflow.Ellipsis
                    )
                    Text(
                        "${Format.size(item.size)} · ${Format.time(item.timeMs)} · ${item.threads} 线程",
                        style = MaterialTheme.typography.labelSmall,
                        color = cs.onSurfaceVariant,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis
                    )
                    Text(
                        "线路：${item.routeName.ifEmpty { "—" }}",
                        style = MaterialTheme.typography.labelSmall,
                        color = cs.onSurfaceVariant,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis
                    )
                }
                Spacer(Modifier.width(8.dp))
                Column(
                    horizontalAlignment = Alignment.End,
                    verticalArrangement = Arrangement.spacedBy(4.dp)
                ) {
                    StatusPill(item.status.label, statusColor, cs.surfaceVariant)
                    if (item.status == HistStatus.COMPLETED) {
                        Text("100%", style = MaterialTheme.typography.labelSmall, color = cs.onSurfaceVariant)
                    } else if (item.size > 0) {
                        Text("${item.percent}%", style = MaterialTheme.typography.labelSmall, color = cs.onSurfaceVariant)
                    }
                }
            }
            if ((item.status == HistStatus.DOWNLOADING || item.status == HistStatus.CANCELED ||
                    item.status == HistStatus.INTERRUPTED || item.status == HistStatus.FAILED) && item.size > 0
            ) {
                LinearProgressIndicator(
                    progress = { item.percent / 100f },
                    modifier = Modifier
                        .fillMaxWidth()
                        .height(5.dp)
                        .clip(RoundedCornerShape(3.dp)),
                    color = if (item.status == HistStatus.FAILED) cs.error else cs.primary,
                    trackColor = cs.surfaceVariant
                )
            }
            if (item.error.isNotEmpty() && item.status != HistStatus.COMPLETED) {
                Text(
                    item.error,
                    style = MaterialTheme.typography.labelSmall,
                    color = if (item.status == HistStatus.FAILED) cs.error else cs.onSurfaceVariant,
                    maxLines = 2,
                    overflow = TextOverflow.Ellipsis
                )
            }
            FlowRow(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(6.dp),
                verticalArrangement = Arrangement.spacedBy(6.dp)
            ) {
                if (item.status != HistStatus.COMPLETED) {
                    SmallActionButton(
                        text = if (isActive) "下载中…" else "重试下载",
                        icon = Icons.Rounded.Refresh,
                        enabled = !state.downloading && !state.testing,
                        emphasized = true,
                        onClick = { vm.onRetryHistory(item.id) }
                    )
                }
                SmallActionButton(
                    text = "打开",
                    icon = Icons.Rounded.FolderOpen,
                    enabled = item.status == HistStatus.COMPLETED,
                    onClick = { onOpen(item) }
                )
                SmallActionButton(
                    text = "分享",
                    icon = Icons.Rounded.Share,
                    enabled = item.status == HistStatus.COMPLETED,
                    onClick = { onShare(item) }
                )
                SmallActionButton(
                    text = "复制链接",
                    icon = Icons.Rounded.ContentCopy,
                    enabled = true,
                    onClick = { vm.copyLink(item) }
                )
                SmallActionButton(
                    text = "删除",
                    icon = Icons.Rounded.Delete,
                    enabled = !isActive,
                    onClick = { onDeleteRequest(item) }
                )
            }
        }
    }
}

@Composable
private fun SmallActionButton(
    text: String,
    icon: ImageVector,
    enabled: Boolean,
    emphasized: Boolean = false,
    onClick: () -> Unit
) {
    val padding = PaddingValues(horizontal = 10.dp, vertical = 0.dp)
    val content: @Composable RowScope.() -> Unit = {
        Icon(icon, contentDescription = null, modifier = Modifier.size(15.dp))
        Spacer(Modifier.width(4.dp))
        Text(text, fontSize = 12.sp, maxLines = 1)
    }
    if (emphasized) {
        FilledTonalButton(
            onClick = onClick,
            enabled = enabled,
            modifier = Modifier.height(34.dp),
            contentPadding = padding,
            shape = RoundedCornerShape(10.dp),
            content = content
        )
    } else {
        OutlinedButton(
            onClick = onClick,
            enabled = enabled,
            modifier = Modifier.height(34.dp),
            contentPadding = padding,
            shape = RoundedCornerShape(10.dp),
            content = content
        )
    }
}

@Composable
private fun EmptyHistory() {
    val cs = MaterialTheme.colorScheme
    Column(
        modifier = Modifier
            .fillMaxWidth()
            .padding(vertical = 48.dp),
        horizontalAlignment = Alignment.CenterHorizontally,
        verticalArrangement = Arrangement.spacedBy(10.dp)
    ) {
        Box(
            modifier = Modifier
                .size(56.dp)
                .clip(RoundedCornerShape(16.dp))
                .background(cs.surfaceVariant),
            contentAlignment = Alignment.Center
        ) {
            Icon(Icons.AutoMirrored.Rounded.InsertDriveFile, contentDescription = null, tint = cs.onSurfaceVariant, modifier = Modifier.size(28.dp))
        }
        Text("暂无下载记录，完成下载后会显示在这里", style = MaterialTheme.typography.bodySmall, color = cs.onSurfaceVariant)
    }
}
