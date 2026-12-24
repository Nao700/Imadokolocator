package jp.nao700.imadoko

import java.io.File
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/** The lists of parks and summits. [date]: when the older of the downloaded ones was fetched. */
data class ListStatus(
    val pota: Boolean = false,
    val sota: Boolean = false,
    val date: String = "",
    val running: Boolean = false,
    val percent: Int? = null,
    val failed: Boolean = false,
    val waiting: Wait = Wait.NONE,
) {
    /** Why the lists were not fetched by themselves. */
    enum class Wait { NONE, OFFLINE, METERED }
}

/** Downloads the public lists of POTA and SOTA and keeps them, converted, in [dir]. */
class SpotLists(private val dir: File, private val cache: File, private val potaUrl: String = POTA_URL, private val sotaUrl: String = SOTA_URL) {
    private val pota = File(dir, "pota.bin")
    private val sota = File(dir, "sota.bin")

    /** Gives the core what was downloaded so far. */
    fun open(): ListStatus {
        val has = Core.setLists(read(pota), read(sota))
        val oldest = listOf(pota, sota).filter { it.isFile }.minOfOrNull { it.lastModified() }
        return ListStatus(pota = has and 1 != 0, sota = has and 2 != 0,
            date = oldest?.let { SimpleDateFormat("yyyy-MM-dd", Locale.JAPAN).format(Date(it)) } ?: "")
    }

    /** Takes a while. False when one of them did not arrive; the old one then stays. */
    fun update(progress: (Int?) -> Unit): Boolean {
        val first = update(potaUrl, pota, false) { p -> progress(p?.let { it / 2 }) }
        val second = update(sotaUrl, sota, true) { p -> progress(p?.let { 50 + it / 2 }) }
        return first && second
    }

    private fun update(url: String, target: File, isSota: Boolean, progress: (Int?) -> Unit): Boolean {
        val csv = File(cache, target.name + ".csv")
        val part = File(dir, target.name + ".part")
        return try {
            fetch(url, csv, progress)
            val today = SimpleDateFormat("yyyyMMdd", Locale.US).format(Date()).toInt()
            val spots = Core.convertList(csv.path.toByteArray(), isSota, today)
            if (spots.isEmpty()) return false
            part.writeBytes(spots)
            part.renameTo(target)
        } catch (_: IOException) {
            false
        } finally {
            csv.delete()
            part.delete()
        }
    }

    // Everything has to arrive: half a list would look like a whole one.
    private fun fetch(url: String, target: File, progress: (Int?) -> Unit) {
        val c = URL(url).openConnection() as HttpURLConnection
        try {
            c.connectTimeout = 15_000
            c.readTimeout = 30_000
            c.useCaches = false
            c.setRequestProperty("User-Agent", "imadoko-locator")
            if (c.responseCode != 200) throw IOException("status ${c.responseCode}")
            val length = c.contentLengthLong  // not known when it comes compressed
            var total = 0L
            var told = -1
            progress(null)
            c.inputStream.use { from ->
                target.outputStream().use { to ->
                    val b = ByteArray(65536)
                    while (true) {
                        val n = from.read(b)
                        if (n < 0) break
                        to.write(b, 0, n)
                        total += n
                        if (total > MAX_BYTES) throw IOException("too long")
                        val percent = if (length > 0) (100 * total / length).toInt() else -1
                        if (percent != told) progress(percent)
                        told = percent
                    }
                }
            }
            if (length >= 0 && total != length) throw IOException("cut off")
        } finally {
            c.disconnect()
        }
    }

    private fun read(f: File): ByteArray? = try {
        f.readBytes()
    } catch (_: IOException) {
        null
    }

    companion object {
        const val POTA_URL = "https://pota.app/all_parks_ext.csv"
        const val SOTA_URL = "https://storage.sota.org.uk/summitslist.csv"
        private const val MAX_BYTES = 100L shl 20  // they have 11 and 25 MB
    }
}
