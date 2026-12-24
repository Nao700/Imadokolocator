package jp.nao700.imadoko

import android.content.Context
import android.net.ConnectivityManager
import android.net.Network
import android.net.NetworkCapabilities
import java.net.Inet4Address
import java.net.InetAddress
import java.net.NetworkInterface

/** The networks this phone is in, or provides itself by tethering. Never the mobile network. */
class Networks(context: Context) {
    private val manager = context.getSystemService(ConnectivityManager::class.java)

    fun routes(): List<Route> {
        val out = mutableListOf<Route>()
        val known = mutableSetOf<String>()
        @Suppress("DEPRECATION")  // the replacement does not tell the state at one moment
        for (network in manager.allNetworks) {
            val link = manager.getLinkProperties(network) ?: continue
            link.interfaceName?.let(known::add)
            val capabilities = manager.getNetworkCapabilities(network) ?: continue
            if (!isLocal(capabilities)) continue
            val broadcasts = link.linkAddresses.mapNotNull { broadcast(it.address, it.prefixLength) }
            if (broadcasts.isNotEmpty()) out += Route(network.toString(), broadcasts) { bind(network, it) }
        }
        // The networks of a hotspot are not in that list. Every socket reaches them.
        val tethered = NetworkInterface.getNetworkInterfaces()?.toList().orEmpty()
            .filter { it.name !in known && it.isUp && !it.isLoopback && !it.isPointToPoint }
            .flatMap { it.interfaceAddresses }
            .filter { it.address.isSiteLocalAddress }
            .mapNotNull { broadcast(it.address, it.networkPrefixLength.toInt()) }
        if (tethered.isNotEmpty()) out += Route("tethering", tethered) {}
        return out
    }

    private fun isLocal(c: NetworkCapabilities) =
        !c.hasTransport(NetworkCapabilities.TRANSPORT_VPN) && (c.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) ||
            c.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET) || c.hasTransport(NetworkCapabilities.TRANSPORT_BLUETOOTH))

    private fun bind(network: Network, socket: java.net.DatagramSocket) = network.bindSocket(socket)
}

fun broadcast(address: InetAddress, prefix: Int): InetAddress? {
    if (address !is Inet4Address || prefix !in 1..30) return null
    val b = address.address
    for (i in prefix until 32) b[i / 8] = (b[i / 8].toInt() or (0x80 shr i % 8)).toByte()
    return InetAddress.getByAddress(b)
}

/** The address of an IPv4 text such as 192.168.1.10; no names, because looking them up needs a network. */
fun parseIpv4(s: String): InetAddress? {
    val parts = s.split('.')
    if (parts.size != 4) return null
    val bytes = parts.map { p -> p.takeIf { it.length in 1..3 && it.all { c -> c in '0'..'9' } }?.toInt() ?: return null }
    if (bytes.any { it > 255 } || bytes[0] == 0) return null
    return InetAddress.getByAddress(ByteArray(4) { bytes[it].toByte() })
}
