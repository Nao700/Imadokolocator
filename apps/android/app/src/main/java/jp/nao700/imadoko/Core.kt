package jp.nao700.imadoko

import java.nio.ByteBuffer

/** The shared C++ core (core/), through cpp/imadoko_jni.cpp. All of it can be called from any thread. */
object Core {
    const val LIVE = 0
    const val LAST = 1
    const val WAIT = 2
    const val OFF = 3

    init {
        System.loadLibrary("imadoko")
    }

    external fun open(muni: ByteBuffer?, spots: ByteBuffer?, parks: ByteBuffer?): Int

    /** Downloaded lists in place of those in the APK. Bits of the result: 1 when there are parks, 2 for summits. */
    external fun setLists(pota: ByteArray?, sota: ByteArray?): Int

    /** A downloaded list as the bytes of a spots.bin; empty when it is something else. [today] is like 20261223. */
    external fun convertList(csvPath: ByteArray, sota: Boolean, today: Int): ByteArray
    private external fun lookUpLines(lat: Double, lon: Double, radiusM: Double, pota: Boolean, sota: Boolean): ByteArray

    /** About the place of the last [lookUp]. Without a time ([utcSeconds] 0), messages for the same place are equal. */
    external fun placeMessage(state: Int, utcSeconds: Long): ByteArray

    /** Metres above the sea, or NaN when the sentence does not tell. */
    external fun nmeaAltitude(sentence: ByteArray): Double

    external fun normalizeLanCode(typed: ByteArray): ByteArray
    external fun makeLanDevice(): ByteArray
    external fun lanStart(code: ByteArray, device: ByteArray, name: ByteArray): Boolean
    external fun lanStop()
    external fun lanSetMessage(message: ByteArray, same: ByteArray)
    external fun lanPoll(nowMs: Long): ByteArray?
    external fun lanReceive(datagram: ByteArray): Boolean
    external fun lanLast(message: ByteArray): ByteArray
    external fun lanState(): Int
    external fun lanReceiverName(): ByteArray

    fun lookUp(lat: Double, lon: Double, radiusM: Double, pota: Boolean, sota: Boolean): Place {
        var grid = ""
        var municipality: Municipality? = null
        val here = mutableListOf<Spot>()
        val near = mutableListOf<Spot>()
        for (line in String(lookUpLines(lat, lon, radiusM, pota, sota), Charsets.UTF_8).lineSequence()) {
            val f = line.split('\t')
            when (f[0]) {
                "GRID" -> grid = f[1]
                "MUNI" -> municipality = Municipality(f[1], f[2], f[3], f[4] == "1")
                "HERE" -> here += Spot(f)
                "NEAR" -> near += Spot(f)
            }
        }
        return Place(lat, lon, grid, municipality, here.filter { !it.sota }, here.firstOrNull { it.sota }, near)
    }
}

/** [kind] is JCC, JCG or empty. Not [exact]: outside every border, so the nearest one was taken. */
class Municipality(val name: String, val number: String, val kind: String, val exact: Boolean)

class Spot(f: List<String>) {
    val sota = f[1] == "SOTA"
    val ref = f[2]
    val name = f[3]
    val altitudeM = f[4].toIntOrNull()
    val points = f[5].toInt()
    val bearingDeg = f[6].toInt()
    val compass = f[7]
    val distanceM = f[8].toInt()
    val hasArea = f[9] == "1"
    val inside = f[10] == "1"
    val areaChanged = f[11] == "1"

    /** Parks with a known area are measured to its edge, everything else to its point. */
    val distanceText: String
        get() = when {
            inside -> "区域内"
            hasArea -> "区域まで " + formatDistance(distanceM)
            else -> formatDistance(distanceM)
        }
}

class Place(
    val lat: Double,
    val lon: Double,
    val grid: String,
    val municipality: Municipality?,
    val parks: List<Spot>,
    val summit: Spot?,
    val near: List<Spot>,
)

fun formatDistance(m: Int): String = if (m < 1000) "$m m" else "%.1f km".format(m / 1000.0)
