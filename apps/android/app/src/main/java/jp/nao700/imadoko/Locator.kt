package jp.nao700.imadoko

import android.Manifest
import android.annotation.SuppressLint
import android.content.Context
import android.content.pm.PackageManager
import android.location.GnssStatus
import android.location.Location
import android.location.LocationListener
import android.location.LocationManager
import android.location.OnNmeaMessageListener
import android.net.ConnectivityManager
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.HandlerThread
import android.os.Looper
import android.os.SystemClock
import android.provider.Settings.Global
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.channels.FileChannel
import kotlin.concurrent.thread

/** What the screen shows. Never changes; a new one is made instead. */
data class Snapshot(
    val permitted: Boolean = true,
    val locationOn: Boolean = true,
    val live: Boolean = false,
    val place: Place? = null,
    val timeMs: Long = 0,            // UTC, of the position
    val altitudeM: Double? = null,   // above the sea
    val accuracyM: Float? = null,
    val satellites: Int? = null,     // used, once there are any in view
    val mock: Boolean = false,
    val lan: LanStatus = LanStatus(),
    val missingData: String = "",
    val lists: ListStatus = ListStatus(),
)

/**
 * Follows the position while someone needs it, the screen or the service that
 * sends to JLOG, and looks the place up. Everything runs on its own thread;
 * [snapshot] and the listeners belong to the main one.
 */
@SuppressLint("StaticFieldLeak")  // only the application context
object Locator {
    private const val STALE_MS = 5000L  // without a new position for this long, the fix is lost

    private val main = Handler(Looper.getMainLooper())
    private val looper = HandlerThread("locator").apply { start() }.looper
    private val worker = Handler(looper)
    private lateinit var context: Context
    private lateinit var manager: LocationManager
    lateinit var settings: Settings
        private set

    var snapshot = Snapshot()
        private set
    private val listeners = mutableSetOf<(Snapshot) -> Unit>()

    // The rest belongs to the worker.
    private val users = mutableSetOf<Any>()
    private var state = Snapshot()
    private var running = false
    private var location: Location? = null
    private var altitude: Double? = null
    private var altitudeAt = 0L
    private var lan: LanLink? = null
    private lateinit var lists: SpotLists
    private var data: List<ByteBuffer?> = emptyList()  // the core reads from these

    fun init(app: Context) {
        if (::context.isInitialized) return
        context = app.applicationContext
        manager = context.getSystemService(LocationManager::class.java)
        settings = Settings(context)
        worker.post(::openData)
    }

    fun listen(f: (Snapshot) -> Unit) {
        listeners += f
        f(snapshot)
    }

    fun ignore(f: (Snapshot) -> Unit) {
        listeners -= f
    }

    fun permitted() = context.checkSelfPermission(Manifest.permission.ACCESS_FINE_LOCATION) == PackageManager.PERMISSION_GRANTED

    /** From now on [user] needs the position. Also to be called when the permission was given. */
    fun acquire(user: Any) {
        worker.post {
            users += user
            start()
            tick()
        }
    }

    fun release(user: Any) {
        worker.post {
            users -= user
            if (users.isEmpty()) stop()
        }
    }

    /** The radius or the kinds in the list were changed. */
    fun refresh() {
        worker.post {
            lookUp()
            publish()
        }
    }

    fun startSending() {
        worker.post {
            stopLan()
            val link = LanLink(parseIpv4(settings.lanAddress), 17391, Networks(context)::routes) { status ->
                worker.post {
                    if (lan == null) return@post  // stopped since
                    state = state.copy(lan = status)
                    publish()
                }
            }
            if (link.start(settings.lanCode, settings.lanDevice, deviceName())) {
                lan = link
                send()
            }
        }
    }

    fun stopSending(done: () -> Unit = {}) {
        worker.post {
            stopLan()
            publish()
            main.post(done)
        }
    }

    private fun stopLan() {
        lan?.stop(Core.placeMessage(Core.OFF, 0))
        lan = null
        state = state.copy(lan = LanStatus())
    }

    private fun deviceName() = Global.getString(context.contentResolver, Global.DEVICE_NAME) ?: Build.MODEL

    private fun openData() {
        val names = listOf("muni.bin", "spots.bin", "parks.bin")
        data = names.map(::map)
        val ok = Core.open(data[0], data[1], data[2])
        lists = SpotLists(context.filesDir, context.cacheDir)
        state = state.copy(missingData = names.filterIndexed { i, _ -> ok shr i and 1 == 0 }.joinToString("、"), lists = lists.open())
        publish()
    }

    /** The first time the app is used, and again until it has worked once. Never by itself where data may cost money. */
    fun fetchListsIfNone() {
        worker.post {
            if (state.lists.pota || state.lists.running) return@post
            val net = context.getSystemService(ConnectivityManager::class.java)
            val wait = when {
                net.activeNetwork == null -> ListStatus.Wait.OFFLINE
                net.isActiveNetworkMetered -> ListStatus.Wait.METERED
                else -> ListStatus.Wait.NONE
            }
            if (wait == ListStatus.Wait.NONE) return@post fetchLists()
            state = state.copy(lists = state.lists.copy(waiting = wait))
            publish()
        }
    }

    fun fetchLists() {
        worker.post {
            if (state.lists.running) return@post
            state = state.copy(lists = state.lists.copy(running = true, percent = null, failed = false, waiting = ListStatus.Wait.NONE))
            publish()
            thread(name = "lists") {
                val ok = lists.update { percent ->
                    worker.post {
                        state = state.copy(lists = state.lists.copy(percent = percent?.takeIf { it >= 0 }))
                        publish()
                    }
                }
                worker.post {
                    state = state.copy(lists = lists.open().copy(failed = !ok))
                    lookUp()
                    publish()
                }
            }
        }
    }

    // The files are stored in the APK as they are, so they need no memory of their own.
    private fun map(name: String): ByteBuffer? = try {
        context.assets.openFd(name).use { fd ->
            fd.createInputStream().use { it.channel.map(FileChannel.MapMode.READ_ONLY, fd.startOffset, fd.length) }
        }
    } catch (_: IOException) {
        null
    }

    @SuppressLint("MissingPermission")  // checked in the first line
    private fun start() {
        if (running || !permitted() || LocationManager.GPS_PROVIDER !in manager.allProviders) return
        running = true
        manager.requestLocationUpdates(LocationManager.GPS_PROVIDER, 1000L, 0f, onLocation, looper)
        manager.registerGnssStatusCallback(onSatellites, worker)
        manager.addNmeaListener(onNmea, worker)
        worker.postDelayed(ticker, 1000)
    }

    private fun stop() {
        if (!running) return
        running = false
        manager.removeUpdates(onLocation)
        manager.unregisterGnssStatusCallback(onSatellites)
        manager.removeNmeaListener(onNmea)
        worker.removeCallbacks(ticker)
        state = state.copy(satellites = null)
        tick()
    }

    private val ticker = object : Runnable {
        override fun run() {
            tick()
            worker.postDelayed(this, 1000)
        }
    }

    private val onLocation = object : LocationListener {
        override fun onLocationChanged(l: Location) {
            location = l
            lookUp()
            tick()
        }

        // Not optional before Android 11.
        override fun onProviderEnabled(provider: String) = tick()
        override fun onProviderDisabled(provider: String) = tick()

        @Deprecated("Never called since Android 10")
        override fun onStatusChanged(provider: String?, status: Int, extras: Bundle?) = Unit
    }

    private val onSatellites = object : GnssStatus.Callback() {
        override fun onSatelliteStatusChanged(s: GnssStatus) {
            state = state.copy(satellites = (0 until s.satelliteCount).count(s::usedInFix))
        }
    }

    private val onNmea = OnNmeaMessageListener { sentence, _ ->
        val v = Core.nmeaAltitude(sentence.toByteArray())
        if (!v.isNaN()) {
            altitude = v
            altitudeAt = SystemClock.elapsedRealtime()
        }
    }

    private fun age(l: Location) = SystemClock.elapsedRealtime() - l.elapsedRealtimeNanos / 1_000_000

    @Suppress("DEPRECATION")  // isFromMockProvider: isMock is new in Android 12
    private fun lookUp() {
        val l = location ?: return
        val place = Core.lookUp(l.latitude, l.longitude, settings.radiusKm * 1000.0, settings.pota, settings.sota)
        state = state.copy(
            place = place, timeMs = l.time,
            accuracyM = if (l.hasAccuracy()) l.accuracy else null,
            altitudeM = altitudeOf(l),
            mock = l.isFromMockProvider,
        )
    }

    private fun altitudeOf(l: Location): Double? = when {
        Build.VERSION.SDK_INT >= 34 && l.hasMslAltitude() -> l.mslAltitudeMeters
        altitude != null && SystemClock.elapsedRealtime() - altitudeAt < STALE_MS -> altitude
        else -> null
    }

    private fun tick() {
        val l = location
        state = state.copy(
            permitted = permitted(),
            locationOn = manager.isProviderEnabled(LocationManager.GPS_PROVIDER),
            live = running && l != null && age(l) < STALE_MS,
        )
        send()
        publish()
    }

    private fun send() {
        val link = lan ?: return
        val s = when {
            state.place == null -> Core.WAIT
            state.live -> Core.LIVE
            else -> Core.LAST
        }
        link.send(Core.placeMessage(s, state.timeMs / 1000), Core.placeMessage(s, 0))
    }

    private fun publish() {
        val s = state
        main.post {
            snapshot = s
            listeners.toList().forEach { it(s) }
        }
    }
}
