package jp.nao700.imadoko

import java.io.IOException
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.SocketAddress
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit
import kotlin.concurrent.thread

/**
 * A network that JLOG can be in. A phone is often in several at once, and one
 * without internet is used only by the sockets that [bind] ties to it.
 */
class Route(val key: String, val broadcasts: List<InetAddress>, val bind: (DatagramSocket) -> Unit)

data class LanStatus(val state: Int = STOPPED, val noNetwork: Boolean = false, val receiver: String = "") {
    companion object {
        const val STOPPED = 0
        const val SEARCHING = 1
        const val CONNECTED = 2
        const val DELIVERED = 3
    }
}

/**
 * Sends the place to JLOG on the LAN (docs/lan-link.md). The core makes and reads
 * the datagrams; this has the sockets, and the threads for them: one for each
 * socket that only listens, and one for all the rest. Used once: [start], [send]..., [stop].
 */
class LanLink(
    private val address: InetAddress?,
    private val port: Int,
    private val routes: () -> List<Route>,
    private val onStatus: (LanStatus) -> Unit,
) {
    private sealed interface Event
    private class Message(val text: ByteArray, val same: ByteArray) : Event
    private class Arrival(val datagram: ByteArray, val from: SocketAddress, val socket: DatagramSocket) : Event
    private class Stop(val message: ByteArray) : Event

    private val events = LinkedBlockingQueue<Event>()
    private val sockets = mutableMapOf<String, DatagramSocket>()
    private var peer: SocketAddress? = null
    private var peerSocket: DatagramSocket? = null
    private var noNetwork = false
    private var reported = LanStatus()
    private var worker: Thread? = null

    /** False when the code is wrong. */
    fun start(code: String, device: String, name: String): Boolean {
        if (!Core.lanStart(code.toByteArray(), device.toByteArray(), name.toByteArray())) return false
        worker = thread(name = "lan") { run() }
        return true
    }

    /** At once when [same] differs from before; the core repeats it otherwise. */
    fun send(text: ByteArray, same: ByteArray) {
        events += Message(text, same)
    }

    /** Sends [message] as the last one, if JLOG is there, and waits until that is done. */
    fun stop(message: ByteArray) {
        events += Stop(message)
        worker?.join(2000)
    }

    private fun run() {
        while (true) {
            when (val e = events.poll(500, TimeUnit.MILLISECONDS)) {
                is Message -> Core.lanSetMessage(e.text, e.same)
                is Arrival -> if (Core.lanReceive(e.datagram)) {
                    peer = e.from
                    peerSocket = e.socket
                }
                is Stop -> {
                    val datagram = Core.lanLast(e.message)
                    // Nobody waits for an answer any more, so a lost one is made up for by the copies.
                    if (datagram.isNotEmpty()) repeat(3) { transmit(peerSocket, datagram, peer) }
                    Core.lanStop()
                    sockets.values.forEach { it.close() }
                    return
                }
                null -> Unit
            }
            pump()
            report()
        }
    }

    private fun report() {
        val state = Core.lanState()
        val name = if (state >= LanStatus.CONNECTED) String(Core.lanReceiverName(), Charsets.UTF_8) else ""
        val status = LanStatus(state, noNetwork, name)
        if (status == reported) return
        reported = status
        onStatus(status)
    }

    private fun pump() {
        while (true) {
            val d = Core.lanPoll(System.nanoTime() / 1_000_000) ?: return
            val datagram = d.copyOfRange(1, d.size)
            noNetwork = !if (d[0] == 'S'.code.toByte()) search(datagram) else transmit(peerSocket, datagram, peer)
        }
    }

    private fun search(datagram: ByteArray): Boolean {
        val now = routes()
        val gone = sockets.keys - now.map { it.key }.toSet()
        for (key in gone) sockets.remove(key)?.close()
        var sent = false
        for (r in now) {
            val socket = sockets[r.key] ?: open(r) ?: continue
            for (to in address?.let(::listOf) ?: r.broadcasts)
                sent = transmit(socket, datagram, InetSocketAddress(to, port)) || sent
        }
        return sent
    }

    private fun open(r: Route): DatagramSocket? {
        val socket = DatagramSocket()
        try {
            socket.broadcast = true
            r.bind(socket)
        } catch (_: IOException) {  // the network has just gone
            socket.close()
            return null
        }
        sockets[r.key] = socket
        thread(name = "lan-" + r.key, isDaemon = true) { listen(socket) }
        return socket
    }

    private fun transmit(socket: DatagramSocket?, datagram: ByteArray, to: SocketAddress?): Boolean = try {
        socket?.send(DatagramPacket(datagram, datagram.size, to))
        socket != null
    } catch (_: IOException) {
        false
    }

    /** Until the socket is closed. */
    private fun listen(socket: DatagramSocket) {
        val packet = DatagramPacket(ByteArray(4097), 4097)
        while (!socket.isClosed) {
            try {
                packet.length = 4097
                socket.receive(packet)
                events += Arrival(packet.data.copyOf(packet.length), packet.socketAddress, socket)
            } catch (_: IOException) {
                // Closed, or about one datagram, such as "nobody listens there".
                if (!socket.isClosed) Thread.sleep(200)
            }
        }
    }
}
