package jp.nao700.imadoko

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.Build
import android.os.IBinder
import android.os.PowerManager

/** Keeps the position and the sending to JLOG going while the screen is off or another app is in front. */
class SendService : Service() {
    private lateinit var notifications: NotificationManager
    private var wakeLock: PowerManager.WakeLock? = null
    private var shown = ""
    private val listener = { s: Snapshot -> show(s) }

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onCreate() {
        Locator.init(this)
        notifications = getSystemService(NotificationManager::class.java)
        notifications.createNotificationChannel(
            NotificationChannel(CHANNEL, "JLOG への送信", NotificationManager.IMPORTANCE_LOW))
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        if (intent?.action == ACTION_STOP) {
            Locator.settings.jlog = false
            stopSelf()
            return START_NOT_STICKY
        }
        shown = lanText(Locator.snapshot)
        try {
            if (Build.VERSION.SDK_INT >= 29)
                startForeground(ID, notification(shown), ServiceInfo.FOREGROUND_SERVICE_TYPE_LOCATION)
            else
                startForeground(ID, notification(shown))
        } catch (_: SecurityException) {  // the permission for the position was taken back
            stopSelf()
            return START_NOT_STICKY
        }
        if (wakeLock == null) {
            // JLOG forgets the place when nothing arrives for a while.
            wakeLock = getSystemService(PowerManager::class.java)
                .newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "imadoko:send").apply { acquire() }
            Locator.acquire(this)
            Locator.listen(listener)
        }
        Locator.startSending()  // again, when the target was changed
        return START_NOT_STICKY
    }

    override fun onDestroy() {
        Locator.ignore(listener)
        val lock = wakeLock
        Locator.stopSending { lock?.release() }
        Locator.release(this)
    }

    private fun show(s: Snapshot) {
        val text = lanText(s)
        if (text == shown) return
        shown = text
        notifications.notify(ID, notification(text))
    }

    private fun notification(text: String): Notification {
        val open = PendingIntent.getActivity(this, 0, Intent(this, MainActivity::class.java), PendingIntent.FLAG_IMMUTABLE)
        val stop = PendingIntent.getService(
            this, 1, Intent(this, SendService::class.java).setAction(ACTION_STOP), PendingIntent.FLAG_IMMUTABLE)
        return Notification.Builder(this, CHANNEL)
            .setSmallIcon(R.drawable.ic_notification)
            .setContentTitle("いまどこロケーター")
            .setContentText(text)
            .setContentIntent(open)
            .setOngoing(true)
            .setOnlyAlertOnce(true)
            .addAction(Notification.Action.Builder(null, "送信をやめる", stop).build())
            .build()
    }

    companion object {
        private const val CHANNEL = "send"
        private const val ID = 1
        private const val ACTION_STOP = "stop"

        /** Only while the app is on the screen: Android gives the position to no other start. */
        fun start(context: Context) {
            context.startForegroundService(Intent(context, SendService::class.java))
        }

        fun stop(context: Context) {
            context.stopService(Intent(context, SendService::class.java))
        }
    }
}

fun lanText(s: Snapshot): String {
    val name = if (s.lan.receiver.isEmpty()) "JLOG" else s.lan.receiver + " の JLOG"
    return when {
        s.lan.noNetwork -> "Wi-Fi などの LAN につながっていません"
        s.lan.state == LanStatus.DELIVERED -> if (s.place == null) "$name につながりました。測位を待っています" else "$name へ送信中"
        s.lan.state == LanStatus.CONNECTED -> "$name の返事を待っています"
        else -> "LAN で JLOG を探しています"
    }
}
