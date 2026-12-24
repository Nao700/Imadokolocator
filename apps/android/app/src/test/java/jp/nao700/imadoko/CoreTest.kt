package jp.nao700.imadoko

import com.sun.net.httpserver.HttpServer
import java.io.File
import java.net.InetAddress
import java.net.InetSocketAddress
import java.nio.file.Files
import java.util.concurrent.TimeUnit
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/** The core and the sending through the library for the PC. */
class CoreTest {
    private val code = "0123-4567-89AB-CDE4"
    private val loopback = InetAddress.getByName("127.0.0.1")

    @Test
    fun gridAndMessageWithoutData() {
        val place = Core.lookUp(33.76776, 133.11514, 20000.0, true, true)
        assertEquals("PM63ns", place.grid)
        assertNull(place.municipality)
        val message = String(Core.placeMessage(Core.LIVE, 1797904956), Charsets.UTF_8)
        assertTrue(message, "<APP_IMADOKO_STATE:4>LIVE <APP_IMADOKO_TIME:16>20261222T020236Z <MY_GRIDSQUARE:6>PM63ns" in message)
        assertFalse("TIME" in String(Core.placeMessage(Core.LIVE, 0)))
    }

    @Test
    fun altitudeFromNmea() {
        val gga = "GNGGA,020236.00,33.0000,N,13300.0000,E,1,09,0.7,1346.8,M,33.1,M,,"
        val sentence = "$" + gga + "*%02X".format(gga.fold(0) { x, c -> x xor c.code })
        assertEquals(1346.8, Core.nmeaAltitude(sentence.toByteArray()), 1e-6)
        assertEquals(1346.8, Core.nmeaAltitude("$sentence\r\n".toByteArray()), 1e-6)
        assertTrue(Core.nmeaAltitude("\$GPGSV,1,1,00*79".toByteArray()).isNaN())
    }

    @Test
    fun addresses() {
        assertEquals("192.168.43.255", broadcast(InetAddress.getByName("192.168.43.7"), 24)!!.hostAddress)
        assertEquals("172.20.10.15", broadcast(InetAddress.getByName("172.20.10.2"), 28)!!.hostAddress)
        assertNull(broadcast(InetAddress.getByName("10.0.0.1"), 32))
        assertEquals("192.168.1.10", parseIpv4("192.168.1.10")!!.hostAddress)
        for (bad in listOf("", "192.168.1", "192.168.1.256", "jlog", "0.0.0.0", "1.2.3.4.5", "1..2.3")) assertNull(bad, parseIpv4(bad))
        assertEquals("0123456789ABCDE4", String(Core.normalizeLanCode("o123 4567 89ab cde4".toByteArray())))
        assertEquals("", String(Core.normalizeLanCode("0123-4567-89AB-CDE5".toByteArray())))
    }

    /** With the stand-in for JLOG, which speaks the protocol on its own. */
    @Test
    fun sendsToJlog() {
        val port = 27391
        val listener = ProcessBuilder("python3", "tools/jlog/listen.py", "--lan", code, "--port", "$port")
            .directory(File(System.getProperty("imdk.root")!!)).redirectErrorStream(true).start()
        val lines = listener.inputStream.bufferedReader()
        try {
            assertTrue(lines.readLine().startsWith("0.0.0.0"))
            val seen = mutableListOf<LanStatus>()
            // Without an address, to the broadcast address of a network; here that is this PC.
            val link = LanLink(null, port, { listOf(Route("test", listOf(loopback)) {}) }) { synchronized(seen) { seen += it } }
            assertTrue(link.start(code, String(Core.makeLanDevice()), "試験の電話"))
            Core.lookUp(33.76776, 133.11514, 20000.0, true, true)
            link.send(Core.placeMessage(Core.LIVE, 1797904956), Core.placeMessage(Core.LIVE, 0))
            val first = lines.readLine()
            assertTrue(first, "試験の電話" in first && "'LIVE'" in first && "'MY_GRIDSQUARE': 'PM63ns'" in first)
            Thread.sleep(700)
            synchronized(seen) {
                assertEquals(LanStatus.DELIVERED, seen.last().state)
                assertTrue(seen.last().receiver.isNotEmpty())
            }
            // A change goes out at once, not with the next repetition after 5 seconds.
            val before = System.nanoTime()
            link.send(Core.placeMessage(Core.LAST, 1797904956), Core.placeMessage(Core.LAST, 0))
            assertTrue("'LAST'" in lines.readLine())
            assertTrue(System.nanoTime() - before < 1_000_000_000)
            link.stop(Core.placeMessage(Core.OFF, 0))
            assertTrue("'OFF'" in lines.readLine())
            assertEquals(LanStatus.STOPPED, Core.lanState())
        } finally {
            listener.destroy()
            listener.waitFor(5, TimeUnit.SECONDS)
        }
    }

    /** The lists as they are published, from a server on this PC. */
    @Test
    fun downloadsTheLists() {
        val fixtures = File(System.getProperty("imdk.root")!!, "tests/fixtures")
        val answers = mutableMapOf(
            "/pota" to (200 to File(fixtures, "pota_sample.csv").readBytes()), "/sota" to (200 to File(fixtures, "sota_sample.csv").readBytes()))
        val server = HttpServer.create(InetSocketAddress(loopback, 0), 0)
        server.createContext("/") { e ->
            val (status, body) = answers.getValue(e.requestURI.path)
            e.sendResponseHeaders(status, body.size.toLong())
            e.responseBody.use { it.write(body) }
        }
        server.start()
        val dir = Files.createTempDirectory("lists").toFile()
        try {
            val url = "http://127.0.0.1:${server.address.port}"
            val lists = SpotLists(dir, dir, "$url/pota", "$url/sota")
            assertEquals(ListStatus(), lists.open())
            val seen = mutableListOf<Int?>()
            assertTrue(lists.update { seen += it })
            assertEquals(100, seen.last())
            val status = lists.open()
            assertTrue(status.pota && status.sota && status.date.length == 10)
            val near = Core.lookUp(35.05, 139.02, 50000.0, true, true).near
            assertTrue(near.any { it.sota } && near.any { !it.sota })
            assertEquals(setOf("pota.bin", "sota.bin"), dir.list()!!.toSet())

            // A login page or an error leaves the old lists alone.
            answers["/pota"] = 200 to "<html>login</html>".toByteArray()
            answers["/sota"] = 503 to ByteArray(3)
            assertFalse(lists.update { })
            assertEquals(near.size, Core.lookUp(35.05, 139.02, 50000.0, true, true).near.size)
            assertEquals(status, lists.open())
            assertEquals(setOf("pota.bin", "sota.bin"), dir.list()!!.toSet())
        } finally {
            server.stop(0)
            dir.deleteRecursively()
            Core.setLists(null, null)
        }
    }

    @Test
    fun wrongCodeAndNoNetwork() {
        assertFalse(LanLink(null, 27392, { emptyList() }) {}.start("0000", String(Core.makeLanDevice()), "x"))
        var status = LanStatus()
        val link = LanLink(null, 27392, { emptyList() }) { status = it }
        assertTrue(link.start(code, String(Core.makeLanDevice()), "x"))
        link.send("a".toByteArray(), "a".toByteArray())
        Thread.sleep(500)
        assertTrue(status.noNetwork)
        link.stop("b".toByteArray())
    }
}
