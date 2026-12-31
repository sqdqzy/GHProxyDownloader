package com.ghproxy.downloader.core

/** One built-in GitHub acceleration mirror. */
data class MirrorDef(val name: String, val prefix: String)

/**
 * The 35 routes used for speed tests and downloads:
 *  - indices 0..33: the 34 built-in mirrors
 *  - index 34 (ROUTE_DIRECT): GitHub direct, no proxy
 */
object Mirrors {
    const val MIRROR_COUNT = 34
    const val ROUTE_DIRECT = MIRROR_COUNT
    const val ROUTE_COUNT = MIRROR_COUNT + 1
    const val DIRECT_NAME = "GitHub 直连"

    /** Order matches the product brief (same as the Windows edition). */
    val list: List<MirrorDef> = listOf(
        MirrorDef("shturl.cc/", "https://shturl.cc/"),
        MirrorDef("ghproxy.com", "https://ghproxy.com/"),
        MirrorDef("shturl.cc/6", "https://shturl.cc/6/"),
        MirrorDef("mirror.ghproxy.com", "https://mirror.ghproxy.com/"),
        MirrorDef("gh-proxy.com", "https://gh-proxy.com/"),
        MirrorDef("hub.gitmirror.com", "https://hub.gitmirror.com/"),
        MirrorDef("github.moeyy.xyz", "https://github.moeyy.xyz/"),
        MirrorDef("github.abskoop.workers.dev", "https://github.abskoop.workers.dev/"),
        MirrorDef("gh.h233.eu.org", "https://gh.h233.eu.org/"),
        MirrorDef("ghproxy.1888866.xyz", "https://ghproxy.1888866.xyz/"),
        MirrorDef("shturl.cc/i", "https://shturl.cc/i/"),
        MirrorDef("github.boki.moe", "https://github.boki.moe/"),
        MirrorDef("shturl.cc/Jf", "https://shturl.cc/Jf/"),
        MirrorDef("gh.jasonzeng.dev", "https://gh.jasonzeng.dev/"),
        MirrorDef("gh.monlor.com", "https://gh.monlor.com/"),
        MirrorDef("fastgit.cc", "https://fastgit.cc/"),
        MirrorDef("shturl.cc/I6E96o", "https://shturl.cc/I6E96o/"),
        MirrorDef("firewall.lxstd.org", "https://firewall.lxstd.org/"),
        MirrorDef("github.ednovas.xyz", "https://github.ednovas.xyz/"),
        MirrorDef("ghfile.geekertao.top", "https://ghfile.geekertao.top/"),
        MirrorDef("gh.chjina.com", "https://gh.chjina.com/"),
        MirrorDef("ghpxy.hwinzniej.top", "https://ghpxy.hwinzniej.top/"),
        MirrorDef("cdn.crashmc.com", "https://cdn.crashmc.com/"),
        MirrorDef("shturl.cc/w6", "https://shturl.cc/w6/"),
        MirrorDef("gitproxy.mrhjx.cn", "https://gitproxy.mrhjx.cn/"),
        MirrorDef("ghproxy.cxkpro.top", "https://ghproxy.cxkpro.top/"),
        MirrorDef("shturl.cc/2", "https://shturl.cc/2/"),
        MirrorDef("github.limoruirui.com", "https://github.limoruirui.com/"),
        MirrorDef("gh.llkk.cc", "https://gh.llkk.cc/"),
        MirrorDef("down.npee.cn", "https://down.npee.cn/"),
        MirrorDef("gh.nxnow.top", "https://gh.nxnow.top/"),
        MirrorDef("gh.zwy.one", "https://gh.zwy.one/"),
        MirrorDef("ghproxy.monkeyray.net", "https://ghproxy.monkeyray.net/"),
        MirrorDef("gh.xx9527.cn", "https://gh.xx9527.cn/")
    )

    fun routeName(routeIndex: Int): String = when {
        routeIndex == ROUTE_DIRECT -> DIRECT_NAME
        routeIndex in 0 until MIRROR_COUNT -> list[routeIndex].name
        else -> ""
    }

    fun buildMirrorUrl(mirrorIndex: Int, canonical: String): String? {
        if (mirrorIndex !in 0 until MIRROR_COUNT || canonical.isEmpty()) return null
        return list[mirrorIndex].prefix + canonical
    }

    /** Builds the URL for a route; the direct route simply returns the canonical URL. */
    fun buildRouteUrl(routeIndex: Int, canonical: String): String? = when {
        canonical.isEmpty() -> null
        routeIndex == ROUTE_DIRECT -> canonical
        else -> buildMirrorUrl(routeIndex, canonical)
    }
}
