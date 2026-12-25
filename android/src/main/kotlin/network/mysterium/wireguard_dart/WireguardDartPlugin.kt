package network.mysterium.wireguard_dart

import android.app.Activity
import android.content.Context
import android.content.Intent
import android.os.Build
import android.util.Log
import com.wireguard.android.backend.Backend
import com.wireguard.android.backend.GoBackend
import com.wireguard.android.backend.Tunnel
import com.wireguard.crypto.KeyPair
import io.flutter.embedding.android.FlutterActivity
import io.flutter.embedding.android.FlutterFragmentActivity
import io.flutter.embedding.engine.plugins.FlutterPlugin
import io.flutter.embedding.engine.plugins.activity.ActivityAware
import io.flutter.embedding.engine.plugins.activity.ActivityPluginBinding
import io.flutter.plugin.common.EventChannel
import io.flutter.plugin.common.MethodCall
import io.flutter.plugin.common.MethodChannel
import io.flutter.plugin.common.PluginRegistry
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch

const val PERMISSIONS_REQUEST_CODE = 10014

class WireguardDartPlugin : FlutterPlugin, MethodChannel.MethodCallHandler, ActivityAware,
    PluginRegistry.ActivityResultListener {

    private lateinit var channel: MethodChannel
    private lateinit var statusChannel: EventChannel
    private lateinit var statusBroadcaster: ConnectionStatusBroadcaster

    private val scope = CoroutineScope(Job() + Dispatchers.Main.immediate)
    private var backend: Backend? = null
    private var havePermission = false
    private lateinit var context: Context
    private var activity: Activity? = null
    private var tunnel: WireguardTunnel? = null
    private var tunnelName: String? = null
    private val consent = PendingConsent<MethodChannel.Result>()

    private var activityBinding: ActivityPluginBinding? = null


    private var status: ConnectionStatus = ConnectionStatus.disconnected
        set(value) {
            field = value
            if (::statusBroadcaster.isInitialized) {
                statusBroadcaster.send(value)
            }
        }

    private lateinit var notificationPermissionManager: NotificationPermissionManager

    companion object {
        private const val TAG = "WireguardDartPlugin"
    }

    override fun onAttachedToEngine(binding: FlutterPlugin.FlutterPluginBinding) {
        notificationPermissionManager = NotificationPermissionManager()
        channel = MethodChannel(binding.binaryMessenger, "wireguard_dart")
        statusChannel = EventChannel(binding.binaryMessenger, "wireguard_dart/status")
        statusBroadcaster = ConnectionStatusBroadcaster()
        statusChannel.setStreamHandler(statusBroadcaster)
        context = binding.applicationContext

        // Initialize WireguardBackend singleton before usage
        WireguardBackend.init(context, scope)

        // Subscribe plugin status Channel to backend statusFlow (single collector)
        scope.launch {
            WireguardBackend.instance.statusFlow.collect { s ->
                status = s
            }
        }

        // Launch backend creation
        scope.launch(Dispatchers.IO) {
            try {
                backend = GoBackend(context)
            } catch (e: Throwable) {
                Log.e(TAG, "createBackend error", e)
            }
        }

        channel.setMethodCallHandler(this)
    }

    override fun onDetachedFromEngine(binding: FlutterPlugin.FlutterPluginBinding) {
        channel.setMethodCallHandler(null)
    }

    // Activity aware handling - permissions
    override fun onAttachedToActivity(activityPluginBinding: ActivityPluginBinding) {
        this.activity = when (activityPluginBinding.activity) {
            is FlutterFragmentActivity -> activityPluginBinding.activity as FlutterFragmentActivity
            is FlutterActivity -> activityPluginBinding.activity as FlutterActivity
            else -> null
        }
        activityPluginBinding.addRequestPermissionsResultListener(notificationPermissionManager)
        activityPluginBinding.addActivityResultListener(this)
        activityBinding = activityPluginBinding
    }

    override fun onDetachedFromActivityForConfigChanges() {
        activityBinding?.removeRequestPermissionsResultListener(notificationPermissionManager)
        activityBinding?.removeActivityResultListener(this)
        activityBinding = null
        activity = null
    }

    // The new binding has none of the old one's listeners: without them a consent result goes nowhere.
    override fun onReattachedToActivityForConfigChanges(activityPluginBinding: ActivityPluginBinding) =
        onAttachedToActivity(activityPluginBinding)

    override fun onDetachedFromActivity() {
        onDetachedFromActivityForConfigChanges()
        // The dialog's result can no longer arrive, so the waiting call is answered here.
        consent.take()?.let { flutterError(it, "err_setup_tunnel", "Activity detached during consent") }
    }

    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?): Boolean {
        // Forward activity result to NotificationPermissionManager
        if (::notificationPermissionManager.isInitialized) {
            if (notificationPermissionManager.handleActivityResult(requestCode, resultCode, data)) {
                return true
            }
        }

        // Existing VPN permission handling
        if (requestCode == PERMISSIONS_REQUEST_CODE) {
            havePermission = resultCode == Activity.RESULT_OK
            // Taken, not read: a later consent result must not answer the same call again.
            consent.take()?.let { callback ->
                if (havePermission) {
                    flutterSuccess(callback, null)
                } else {
                    flutterError(callback, "err_setup_tunnel", "Permissions are not given")
                }
            }
            return true
        }

        return false
    }

    // --- Utilities ---
    private fun flutterSuccess(result: MethodChannel.Result, o: Any?) {
        scope.launch(Dispatchers.Main) { result.success(o) }
    }

    private fun flutterError(result: MethodChannel.Result, error: String) {
        scope.launch(Dispatchers.Main) { result.error(error, null, null) }
    }

    private fun flutterError(result: MethodChannel.Result, errorCode: String, errorMessage: String?) {
        scope.launch(Dispatchers.Main) { result.error(errorCode, errorMessage, null) }
    }

    private fun flutterNotImplemented(result: MethodChannel.Result) {
        scope.launch(Dispatchers.Main) { result.notImplemented() }
    }

    // === Dart exposed methods ===
    override fun onMethodCall(call: MethodCall, result: MethodChannel.Result) {
        when (call.method) {
            "nativeInit" -> flutterSuccess(result, "")
            "generateKeyPair" -> generateKeyPair(result)
            "setupTunnel" -> setupTunnel(
                call.argument<String>("tunnelName").toString(),
                result
            )

            "checkTunnelConfiguration" -> checkTunnelConfiguration(
                call.argument<String>("tunnelName").toString(), result
            )

            "connect" -> connect(call.argument<String>("cfg").toString(), result)
            "disconnect" -> disconnect(result)
            "status" -> status(result)
            "tunnelStatistics" -> statistics(result)
            "checkNotificationPermission" -> checkNotificationPermission(result)
            "requestNotificationPermission" -> requestNotificationPermission(result)
            "openAppNotificationSettings" -> openNotificationPermissionSettings(result)
            else -> flutterNotImplemented(result)
        }
    }

    private fun generateKeyPair(result: MethodChannel.Result) {
        val keyPair = KeyPair()
        flutterSuccess(
            result,
            hashMapOf(
                "privateKey" to keyPair.privateKey.toBase64(),
                "publicKey" to keyPair.publicKey.toBase64()
            )
        )
    }

    private fun setupTunnel(tunnelName: String, result: MethodChannel.Result) {
        if (Tunnel.isNameInvalid(tunnelName)) {
            flutterError(result, "Tunnel name is invalid")
            return
        }
        val intent = GoBackend.VpnService.prepare(activity ?: context)
        havePermission = intent == null
        if (intent == null) {
            initTunnel(tunnelName)
            flutterSuccess(result, null)
            return
        }
        val host = activity
        if (host == null) {
            flutterError(result, "err_setup_tunnel", "Activity is not attached")
            return
        }
        // One dialog at a time: a second would answer one call twice and leave the other waiting.
        if (!consent.hold(result)) {
            flutterError(result, "err_setup_tunnel", "A consent dialog is already open")
            return
        }
        // Only once accepted: a refused call must not rename the tunnel the waiting one set up.
        initTunnel(tunnelName)
        try {
            host.startActivityForResult(intent, PERMISSIONS_REQUEST_CODE)
        } catch (e: Exception) {
            // No dialog, so no result will ever release the call.
            consent.take()?.let {
                flutterError(it, "err_setup_tunnel", "Could not open the consent dialog: ${e.message}")
            }
        }
    }

    private fun initTunnel(tunnelName: String) {
        this.tunnelName = tunnelName
        tunnel = WireguardTunnel(tunnelName) { state ->
            status = ConnectionStatus.fromTunnelState(state)
        }
        status = WireguardBackend.instance.statusFlow.value
    }

    private fun checkTunnelConfiguration(tunnelName: String, result: MethodChannel.Result) {
        // Consent is per-app, so the application context answers this as well as
        // the activity does — and prepare() throws on a null one, which happens
        // whenever the plugin is detached from the activity.
        val intent = GoBackend.VpnService.prepare(activity ?: context)
        havePermission = intent == null
        if (havePermission) initTunnel(tunnelName)
        flutterSuccess(result, havePermission)
    }

    private fun connect(cfg: String, result: MethodChannel.Result) {
        val tunnelName = tunnelName ?: run {
            flutterError(result, "Tunnel name is not set")
            return
        }

        status = ConnectionStatus.connecting
        Log.d(TAG, "Preparing to start WireguardWrapperService for tunnel '$tunnelName'")

        scope.launch(Dispatchers.IO) {
            try {
                if (!havePermission) {
                    checkPermission()
                    throw Exception("Permissions are not given")
                }
                WireguardBackend.instance.connectFromService(cfg, tunnelName, context)
                Log.d(TAG, "Tunnel '$tunnelName' successfully connected")
                flutterSuccess(result, "")
            } catch (e: WireguardConnectionException) {
                Log.e(TAG, "connectFromService failed: ${e.details}")
                flutterError(result, e.errorCode, e.details)
            } catch (e: Exception) {
                Log.e(TAG, "connectFromService failed", e)
                flutterError(
                    result,
                    "Connection failed: ${e.message}\n${Log.getStackTraceString(e)}"
                )
            }
        }
    }


    private fun disconnect(result: MethodChannel.Result) {
        val tunnelName = tunnelName ?: run {
            flutterError(result, "Tunnel name is not set")
            return
        }

        status = ConnectionStatus.disconnecting
        Log.d(TAG, "Preparing to disconnect tunnel '$tunnelName'")

        scope.launch(Dispatchers.IO) {
            try {
                WireguardBackend.instance.closeVpnTunnel(withStateChange = true, context)
                Log.d(TAG, "Tunnel '$tunnelName' successfully disconnected")
                flutterSuccess(result, "")
            } catch (e: Exception) {
                Log.e(TAG, "closeVpnTunnel failed", e)
                flutterError(result, e.message ?: "Disconnect failed")
            }
        }

        // **Do not start the service on disconnect** — notification will be removed by service
        Log.d(TAG, "Disconnect requested, service will update notification automatically")
    }


    private fun statistics(result: MethodChannel.Result) {
        scope.launch(Dispatchers.IO) {
            try {
                val stats = WireguardBackend.instance.getStatisticsSnapshot()
                // Serialising a null snapshot yields the literal string "null",
                // which the Dart side then cannot decode as a map.
                //
                // Sent as "nothing to read" rather than an error: the stats
                // poll runs while disconnected too, so erroring on every tick
                // would drown the failures worth seeing.
                val json = stats?.toJson()
                Log.d(TAG, "tunnelStatistics -> ${json ?: "null"}")
                flutterSuccess(result, json)
            } catch (e: Throwable) {
                // The class name carries the diagnosis: the message alone is
                // frequently null, and the single-argument flutterError puts
                // its text in the error *code*, leaving the message empty.
                Log.e(TAG, "tunnelStatistics failed", e)
                flutterError(
                    result,
                    "statistics_failed",
                    "${e.javaClass.simpleName}: ${e.message ?: "no message"}",
                )
            }
        }
    }

    // Written by hand rather than reflected: R8 runs on every release build and
    // renames these properties, so a reflective serialiser emits keys Dart
    // cannot read — counters that work in debug and are empty in release.
    private fun TunnelStatistics.toJson(): String =
        "{\"totalDownload\":$totalDownload," +
            "\"totalUpload\":$totalUpload," +
            "\"latestHandshake\":$latestHandshake}"

    private fun checkPermission() {
        // Showing the consent dialog still needs the activity; reading the
        // current state does not, and must not throw when it is gone.
        val intent = GoBackend.VpnService.prepare(activity ?: context)
        if (intent != null) {
            havePermission = false
            activity?.startActivityForResult(intent, PERMISSIONS_REQUEST_CODE)
        } else {
            havePermission = true
        }
    }

    private fun status(result: MethodChannel.Result) {
        flutterSuccess(result, WireguardBackend.instance.statusFlow.value.name)
    }

    private fun requestNotificationPermission(result: MethodChannel.Result) {
        val callback = object : NotificationPermissionCallback {
            override fun onResult(permissionStatus: NotificationPermission) {
                flutterSuccess(result, permissionStatus.name)
            }

            override fun onError(exception: Exception) {
                flutterError(result, exception.message.toString())
            }
        }
        notificationPermissionManager.requestPermission(checkActivity(), callback)
    }

    private fun openNotificationPermissionSettings(result: MethodChannel.Result) {
        try {
            val callback = object : NotificationPermissionCallback {
                override fun onResult(permissionStatus: NotificationPermission) {
                    flutterSuccess(result, permissionStatus.name)
                }

                override fun onError(exception: Exception) {
                    flutterError(result, exception.message.toString())
                }
            }
            notificationPermissionManager.openAppNotificationSettings(checkActivity(), callback)
        } catch (e: Exception) {
            flutterError(result, "ERR_OPEN_NOTIFICATION_SETTINGS", e.message)
        }
    }


    private fun checkNotificationPermission(result: MethodChannel.Result) {
        val status = notificationPermissionManager.checkPermission(checkActivity())
        flutterSuccess(result, status.name)
    }

    private fun checkActivity(): Activity {
        return activity ?: throw ActivityNotAttachedException()
    }
}
