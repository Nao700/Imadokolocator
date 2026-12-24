package jp.nao700.imadoko

import android.Manifest
import android.app.Activity
import android.app.AlertDialog
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Intent
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.provider.Settings.ACTION_APPLICATION_DETAILS_SETTINGS
import android.provider.Settings.ACTION_LOCATION_SOURCE_SETTINGS
import android.view.View
import android.view.ViewGroup
import android.widget.AdapterView
import android.widget.ArrayAdapter
import android.widget.BaseAdapter
import android.widget.CheckBox
import android.widget.EditText
import android.widget.ListView
import android.widget.Spinner
import android.widget.Switch
import android.widget.TextView
import android.widget.Toast
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.TimeZone
import kotlin.math.abs
import kotlin.math.roundToInt

class MainActivity : Activity() {
    private val settings get() = Locator.settings
    private val rows = Rows()
    private val listener = { s: Snapshot -> show(s) }
    private var asked = false
    private lateinit var jlog: Switch

    private val clock = SimpleDateFormat("HH:mm:ss 'JST'", Locale.JAPAN).apply { timeZone = TimeZone.getTimeZone("Asia/Tokyo") }
    private val dateAndClock =
        SimpleDateFormat("M/d HH:mm:ss 'JST'", Locale.JAPAN).apply { timeZone = TimeZone.getTimeZone("Asia/Tokyo") }

    override fun onCreate(saved: Bundle?) {
        super.onCreate(saved)
        Locator.init(this)
        asked = saved?.getBoolean("asked") ?: false
        setContentView(R.layout.main)
        val list = findViewById<ListView>(R.id.list)
        val header = layoutInflater.inflate(R.layout.header, list, false)
        list.addHeaderView(header, null, false)
        list.addFooterView(layoutInflater.inflate(R.layout.footer, list, false), null, false)
        list.adapter = rows
        text(R.id.footer).text = getString(R.string.sources, packageManager.getPackageInfo(packageName, 0).versionName)

        text(R.id.footer).setOnClickListener { showNotices() }

        text(R.id.status).setOnClickListener { fixStatus() }
        header.findViewById<View>(R.id.copy).setOnClickListener { copyGrid() }
        jlog = header.findViewById(R.id.jlog)
        jlog.setOnClickListener { switchJlog(jlog.isChecked) }
        header.findViewById<View>(R.id.target).setOnClickListener { chooseTarget() }

        header.findViewById<View>(R.id.update).setOnClickListener { Locator.fetchLists() }

        val radius = header.findViewById<Spinner>(R.id.radius)
        radius.adapter = ArrayAdapter(this, android.R.layout.simple_spinner_item, RADII_KM.map { "$it km 以内" })
            .apply { setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item) }
        radius.setSelection(RADII_KM.indexOf(settings.radiusKm).coerceAtLeast(0))
        radius.onItemSelectedListener = object : AdapterView.OnItemSelectedListener {
            override fun onItemSelected(parent: AdapterView<*>?, view: View?, position: Int, id: Long) {
                if (settings.radiusKm == RADII_KM[position]) return
                settings.radiusKm = RADII_KM[position]
                Locator.refresh()
            }

            override fun onNothingSelected(parent: AdapterView<*>?) = Unit
        }
        header.findViewById<CheckBox>(R.id.pota).apply {
            isChecked = settings.pota
            setOnCheckedChangeListener { _, on -> settings.pota = on; Locator.refresh() }
        }
        header.findViewById<CheckBox>(R.id.sota).apply {
            isChecked = settings.sota
            setOnCheckedChangeListener { _, on -> settings.sota = on; Locator.refresh() }
        }
    }

    override fun onSaveInstanceState(out: Bundle) {
        super.onSaveInstanceState(out)
        out.putBoolean("asked", asked)
    }

    override fun onStart() {
        super.onStart()
        Locator.listen(listener)
        Locator.acquire(this)
        if (!Locator.permitted() && !asked) askForLocation()
        Locator.fetchListsIfNone()
    }

    override fun onResume() {
        super.onResume()
        // Carry on when Android ended the app, but not twice.
        if (settings.jlog && Locator.permitted() && Locator.snapshot.lan.state == LanStatus.STOPPED) SendService.start(this)
    }

    override fun onStop() {
        super.onStop()
        Locator.ignore(listener)
        Locator.release(this)
    }

    private fun askForLocation() {
        asked = true
        requestPermissions(
            arrayOf(Manifest.permission.ACCESS_FINE_LOCATION, Manifest.permission.ACCESS_COARSE_LOCATION), ASK_LOCATION)
    }

    override fun onRequestPermissionsResult(code: Int, permissions: Array<out String>, results: IntArray) {
        if (code == ASK_LOCATION && Locator.permitted()) Locator.acquire(this)
        // Android shows no question any more after two refusals.
        if (code == ASK_LOCATION_AGAIN) {
            if (Locator.permitted())
                Locator.acquire(this)
            else if (results.isNotEmpty() && !shouldShowRequestPermissionRationale(Manifest.permission.ACCESS_FINE_LOCATION))
                startActivity(Intent(ACTION_APPLICATION_DETAILS_SETTINGS, Uri.fromParts("package", packageName, null)))
        }
    }

    private fun showNotices() {
        val notices = assets.open("notices.txt").use { it.readBytes().toString(Charsets.UTF_8) }
        AlertDialog.Builder(this).setTitle("出典とライセンス").setMessage(notices).setPositiveButton("閉じる", null).show()
    }

    private fun fixStatus() {
        val s = Locator.snapshot
        if (!s.permitted)
            requestPermissions(arrayOf(Manifest.permission.ACCESS_FINE_LOCATION, Manifest.permission.ACCESS_COARSE_LOCATION),
                ASK_LOCATION_AGAIN)
        else if (!s.locationOn)
            startActivity(Intent(ACTION_LOCATION_SOURCE_SETTINGS))
    }

    private fun copyGrid() {
        val grid = Locator.snapshot.place?.grid ?: return
        getSystemService(ClipboardManager::class.java).setPrimaryClip(ClipData.newPlainText("グリッドロケーター", grid))
        // Newer versions of Android tell it themselves.
        if (Build.VERSION.SDK_INT < 33) Toast.makeText(this, "$grid をコピーしました", Toast.LENGTH_SHORT).show()
    }

    private fun switchJlog(on: Boolean) {
        if (on && (settings.lanCode.isEmpty() || !Locator.permitted())) {
            jlog.isChecked = false
            if (Locator.permitted()) chooseTarget(thenSend = true) else fixStatus()
            return
        }
        settings.jlog = on
        if (on) {
            if (Build.VERSION.SDK_INT >= 33) requestPermissions(arrayOf(Manifest.permission.POST_NOTIFICATIONS), ASK_NOTIFICATIONS)
            SendService.start(this)
        } else {
            SendService.stop(this)
        }
        show(Locator.snapshot)
    }

    private fun chooseTarget(thenSend: Boolean = false) {
        val view = layoutInflater.inflate(R.layout.target, null)
        val code = view.findViewById<EditText>(R.id.code)
        val address = view.findViewById<EditText>(R.id.address)
        code.setText(settings.lanCode.chunked(4).joinToString("-"))
        address.setText(settings.lanAddress)
        val dialog = AlertDialog.Builder(this).setTitle("JLOG への送り先").setView(view)
            .setPositiveButton("OK", null).setNegativeButton("キャンセル", null).create()
        dialog.setOnShowListener {
            // Set here, so that the dialog stays open when something is wrong.
            dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener {
                val c = String(Core.normalizeLanCode(code.text.toString().trim().toByteArray()))
                val a = address.text.toString().trim()
                if (c.isEmpty()) {
                    code.error = "登録コードが正しくありません。JLOG に出ている 16 文字を入れてください"
                } else if (a.isNotEmpty() && parseIpv4(a) == null) {
                    address.error = "192.168.1.10 のように入れるか、空欄にしてください"
                } else {
                    settings.lanCode = c
                    settings.lanAddress = a
                    dialog.dismiss()
                    if (thenSend || settings.jlog) switchJlog(true)
                }
            }
        }
        dialog.show()
    }

    private fun text(id: Int): TextView = findViewById(id)

    private fun set(id: Int, s: String, color: Int) {
        text(id).apply {
            if (text.toString() != s) text = s
            setTextColor(getColor(color))
        }
    }

    private fun show(s: Snapshot) {
        val (status, color) = statusOf(s)
        set(R.id.status, "● $status", color)
        set(R.id.time, if (s.live) clock.format(Date(s.timeMs)) else "", R.color.sub)

        // Values from a position that is no longer current are dimmed.
        val ink = if (s.live) R.color.text else R.color.dim
        val sub = if (s.live || s.place == null) R.color.sub else R.color.dim
        val p = s.place
        set(R.id.grid, p?.grid?.ifEmpty { DASH } ?: DASH, ink)
        findViewById<View>(R.id.copy).isEnabled = p != null

        val m = p?.municipality
        set(R.id.place, m?.name ?: if (p == null) DASH else "市区町村の外（海上など）", ink)
        set(R.id.position, when {
            s.missingData.isNotEmpty() -> "このアプリには ${s.missingData} が入っていません。作り直してください"
            p == null -> "測位すると、市区町村名と座標を表示します"
            else -> positionText(s, p)
        }, sub)

        set(R.id.number_label, m?.kind?.ifEmpty { null } ?: "JCC / JCG", R.color.sub)
        set(R.id.number, if (m == null) DASH else m.number.ifEmpty { "番号なし" }, ink)
        set(R.id.number_sub, if (m == null || m.exact) "" else "境界付近のため推定", sub)
        text(R.id.number_sub).visibility = if (m == null || m.exact) View.GONE else View.VISIBLE

        val parks = p?.parks.orEmpty()
        set(R.id.pota_label, if (parks.isEmpty() || parks[0].hasArea) "POTA（2010 年度の区域による推定）" else "POTA（代表点からの推定）",
            R.color.sub)
        set(R.id.pota_ref, if (p == null) DASH else if (parks.isEmpty()) (if (s.lists.pota) "なし" else DASH) else parks.joinToString(" / ") { it.ref }, ink)
        set(R.id.pota_name, when {
            p == null -> ""
            parks.isEmpty() -> if (s.lists.pota) "区域内・代表点の近くにありません" else "公園のリストがまだありません"
            else -> parks.joinToString("\n") { (if (it.areaChanged) "要確認：" else "") + "${it.name}（${it.distanceText}）" }
        }, sub)
        val summit = p?.summit
        set(R.id.sota_ref, if (p == null) DASH else summit?.ref ?: "なし", ink)
        set(R.id.sota_name, when {
            p == null -> ""
            summit == null -> "山頂から 200 m 以内にありません"
            else -> "${summit.name}（${summit.distanceText}）"
        }, sub)

        jlog.isChecked = settings.jlog
        val sending = settings.jlog && s.permitted
        set(R.id.jlog_status, if (sending) lanText(s) else "同じ LAN にある PC の JLOG へ、いまの運用地を送り続けます",
            if (sending && s.lan.state == LanStatus.DELIVERED && !s.lan.noNetwork) R.color.good else R.color.sub)

        set(R.id.near_label, "周辺の POTA / SOTA" + if (p == null) "" else "　${p.near.size} 件", R.color.text)
        set(R.id.lists, listsText(s.lists), if (s.lists.failed || !s.lists.pota && !s.lists.running) R.color.wait else R.color.sub)
        findViewById<View>(R.id.update).isEnabled = !s.lists.running
        rows.show(p?.near.orEmpty())
    }

    private fun statusOf(s: Snapshot): Pair<String, Int> {
        if (!s.permitted) return "正確な位置情報の許可が必要です。ここをタップしてください" to R.color.bad
        if (!s.locationOn) return "端末の位置情報がオフです。ここをタップしてください" to R.color.bad
        if (!s.live)
            return (if (s.place == null) "衛星を探しています。空の見える場所へ" else "測位が途切れました。空の見える場所へ") to R.color.wait
        var text = if (s.mock) "測位中（擬似位置）" else "測位中"
        s.satellites?.let { text += "　衛星 $it" }
        s.accuracyM?.let { text += "　誤差 約 ${it.roundToInt()} m" }
        return text to R.color.good
    }

    private fun listsText(l: ListStatus): String = when {
        l.running -> "POTA と SOTA の公式リストを取得中" + (l.percent?.let { "　$it%" } ?: "")
        l.failed -> "リストを取得できませんでした。ネットにつないで「更新」を押してください"
        l.waiting == ListStatus.Wait.METERED -> "POTA のリストが未取得です。「更新」で取得します（約 16 MB。Wi-Fi なら自動で取得します）"
        !l.pota -> "POTA のリストが未取得です。ネットにつないで「更新」を押してください"
        l.date.isEmpty() -> "POTA / SOTA の公式リスト"
        else -> "POTA / SOTA のリスト取得日 ${l.date}"
    }

    private fun positionText(s: Snapshot, p: Place): String {
        var t = "%s %.5f°　%s %.5f°".format(if (p.lat < 0) "南緯" else "北緯", abs(p.lat), if (p.lon < 0) "西経" else "東経", abs(p.lon))
        s.altitudeM?.let { t += "　標高 ${it.roundToInt()} m" }
        if (!s.live) t += "\n最後に測位できた場所（${dateAndClock.format(Date(s.timeMs))}）"
        return t
    }

    private inner class Rows : BaseAdapter() {
        private var spots = emptyList<Spot>()

        fun show(list: List<Spot>) {
            if (list === spots) return
            spots = list
            notifyDataSetChanged()
        }

        override fun getCount() = spots.size
        override fun getItem(i: Int) = spots[i]
        override fun getItemId(i: Int) = i.toLong()
        override fun isEnabled(i: Int) = false
        override fun areAllItemsEnabled() = false

        override fun getView(i: Int, old: View?, parent: ViewGroup): View {
            val v = old ?: layoutInflater.inflate(R.layout.spot, parent, false)
            val s = spots[i]
            v.findViewById<TextView>(R.id.kind).apply {
                text = if (s.sota) "SOTA" else "POTA"
                setTextColor(getColor(if (s.sota) R.color.sota else R.color.pota))
            }
            v.findViewById<TextView>(R.id.ref).text = s.ref
            v.findViewById<TextView>(R.id.distance).text = s.distanceText
            v.findViewById<TextView>(R.id.name).text =
                s.name + (s.altitudeM?.let { "　$it m" } ?: "") + if (s.sota) "　${s.points} 点" else ""
            v.findViewById<TextView>(R.id.bearing).text = if (s.inside) "" else "${s.compass} ${s.bearingDeg}°"
            return v
        }
    }

    private companion object {
        const val DASH = "―"
        const val ASK_LOCATION = 1
        const val ASK_LOCATION_AGAIN = 2
        const val ASK_NOTIFICATIONS = 3
        val RADII_KM = listOf(5, 10, 20, 50)
    }
}
