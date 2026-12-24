import NetworkExtension
import WireGuardKit
import os

#if os(iOS)
    import Flutter
    import UIKit
#elseif os(macOS)
    import Cocoa
    import FlutterMacOS
#else
    #error("Unsupported platform")
#endif

public class WireguardDartPlugin: NSObject, FlutterPlugin {
    private var vpnManager: NETunnelProviderManager?
    var vpnStatus: NEVPNStatus {
        vpnManager?.connection.status ?? NEVPNStatus.invalid
    }

    public static func register(with registrar: FlutterPluginRegistrar) {
        #if os(iOS)
            let messenger = registrar.messenger()
        #else
            let messenger = registrar.messenger
        #endif
        let channel = FlutterMethodChannel(
            name: "wireguard_dart", binaryMessenger: messenger)

        let instance = WireguardDartPlugin()
        registrar.addMethodCallDelegate(instance, channel: channel)

        let statusChannel = FlutterEventChannel(
            name: "wireguard_dart/status", binaryMessenger: messenger)
        statusChannel.setStreamHandler(ConnectionStatusObserver())
    }

    public func handle(
        _ call: FlutterMethodCall, result: @escaping FlutterResult
    ) {
        switch call.method {
        case "nativeInit":
            result("")
        case "generateKeyPair":
            let privateKey = PrivateKey()
            let privateKeyResponse: [String: Any] = [
                "privateKey": privateKey.base64Key,
                "publicKey": privateKey.publicKey.base64Key,
            ]
            result(privateKeyResponse)
        case "setupTunnel":
            Logger.main.debug("handle setupTunnel")
            guard let args = call.arguments as? [String: Any],
                args["bundleId"] != nil
            else {
                result(
                    nativeFlutterError(message: "required argument: 'bundleId'")
                )
                return
            }
            guard let bundleId = args["bundleId"] as? String, !bundleId.isEmpty
            else {
                result(
                    nativeFlutterError(message: "required argument: 'bundleId'")
                )
                return
            }
            guard let tunnelName = args["tunnelName"] as? String,
                !tunnelName.isEmpty
            else {
                result(
                    nativeFlutterError(
                        message: "required argument: 'tunnelName'"))
                return
            }
            Logger.main.debug(
                "Tunnel bundle ID: \(bundleId), name: \(tunnelName)")
            Task {
                do {
                    vpnManager = try await setupProviderManager(
                        bundleId: bundleId, tunnelName: tunnelName)
                    Logger.main.debug("Tunnel setup OK")
                    result("")
                } catch {
                    Logger.main.error("Tunnel setup ERROR: \(error)")
                    result(
                        nativeFlutterError(
                            message: "could not setup VPN tunnel: \(error)"))
                    return
                }
            }
        case "connect":
            Logger.main.debug("handle connect")
            let cfg: String
            if let args = call.arguments as? [String: Any],
                let argCfg = args["cfg"] as? String
            {
                cfg = argCfg
            } else {
                Logger.main.error("Required argument 'cfg' not provided")
                result(nativeFlutterError(message: "required argument: 'cfg'"))
                return
            }
            guard let mgr = vpnManager else {
                Logger.main.error(
                    "Tunnel not initialized, missing 'vpnManager'")
                result(
                    nativeFlutterError(
                        message: "tunnel not initialized, missing 'vpnManager'")
                )
                return
            }
            Logger.main.debug("Connection configuration: \(cfg)")
            Task {
                do {
                    if !mgr.isEnabled {
                        mgr.isEnabled = true
                        try await mgr.saveToPreferences()
                        try await mgr.loadFromPreferences()

                    }

                    try mgr.connection.startVPNTunnel(options: [
                        "cfg": cfg as NSObject
                    ])
                    Logger.main.debug("Start VPN tunnel OK")
                    result("")
                } catch let error as NEVPNError {
                    switch error.code {
                    case .configurationInvalid:
                        Logger.main.error(
                            "Start VPN tunnel ERROR: Configuration is invalid")
                        result(
                            nativeFlutterError(
                                message:
                                    "could not start VPN tunnel: Configuration is invalid"
                            ))
                    case .configurationDisabled:
                        Logger.main.error(
                            "Start VPN tunnel ERROR: Configuration is disabled")
                        result(
                            nativeFlutterError(
                                message:
                                    "could not start VPN tunnel: Configuration is disabled"
                            ))
                    case .connectionFailed:
                        Logger.main.error(
                            "Start VPN tunnel ERROR: Connection failed")
                        result(
                            nativeFlutterError(
                                message:
                                    "could not start VPN tunnel: Connection failed"
                            ))
                    case .configurationStale:
                        Logger.main.error(
                            "Start VPN tunnel ERROR: Configuration is stale")
                        result(
                            nativeFlutterError(
                                message:
                                    "could not start VPN tunnel: Configuration is stale"
                            ))
                    case .configurationReadWriteFailed:
                        Logger.main.error(
                            "Start VPN tunnel ERROR: Configuration read/write failed"
                        )
                        result(
                            nativeFlutterError(
                                message:
                                    "could not start VPN tunnel: Configuration read/write failed"
                            ))
                    case .configurationUnknown:
                        Logger.main.error(
                            "Start VPN tunnel ERROR: Configuration unknown")
                        result(
                            nativeFlutterError(
                                message:
                                    "could not start VPN tunnel: Configuration unknown"
                            ))
                    @unknown default:
                        Logger.main.error(
                            "Start VPN tunnel ERROR: Unknown error")
                        result(
                            nativeFlutterError(
                                message:
                                    "could not start VPN tunnel: Unknown error")
                        )
                    }
                } catch {
                    Logger.main.error("Start VPN tunnel ERROR: \(error)")
                    result(
                        nativeFlutterError(
                            message: "could not start VPN tunnel: \(error)"))
                }
            }
        case "switchServer":
            guard let cfg = (call.arguments as? [String: Any])?["cfg"] as? String else {
                result(nativeFlutterError(message: "required argument: 'cfg'"))
                return
            }
            let fail = { (reason: String) in
                Logger.main.error("Switch server ERROR: \(reason)")
                result(nativeFlutterError(message: "could not switch server: \(reason)"))
            }
            // Reasserting reads as connected on the Dart side: an earlier switch still applying.
            guard let session = vpnManager?.connection as? NETunnelProviderSession,
                session.status == .connected || session.status == .reasserting
            else {
                // Nothing to move in place, as on Android and Windows: the caller connects instead.
                Logger.main.debug("switchServer: no connected tunnel")
                result(false)
                return
            }
            send(
                WireGuardProviderMessage.update(wgQuickConfig: cfg).data, to: session,
                timeout: Self.switchTimeout
            ) { outcome in
                switch outcome {
                case .success(nil):
                    // An extension built before the switch answers nothing to a message it does not know.
                    Logger.main.debug("switchServer: the tunnel extension cannot switch in place")
                    result(false)
                case .success(let reply?):
                    switch WireGuardUpdateReply(data: reply) {
                    case .updated:
                        Logger.main.debug("Switch server OK")
                        result(true)
                    case .failed(let reason):
                        fail(reason)
                    case nil:
                        fail("unreadable reply")
                    }
                case .failure(let error):
                    fail(error.localizedDescription)
                }
            }
        case "disconnect":
            guard let mgr = vpnManager else {
                Logger.main.error(
                    "Tunnel not initialized, missing 'vpnManager'")
                result(
                    nativeFlutterError(
                        message: "tunnel not initialized, missing 'vpnManager'")
                )
                return
            }
            Task {
                mgr.connection.stopVPNTunnel()
                Logger.main.debug("Stop tunnel OK")
                result("")
            }
        case "status":
            if vpnManager != nil {
                Task {
                    result(
                        ConnectionStatus.fromNEVPNStatus(status: vpnStatus)
                            .string())
                }
            } else {
                result(ConnectionStatus.unknown.string())
            }
        case "tunnelStatistics":
            guard let session = vpnManager?.connection as? NETunnelProviderSession else {
                Logger.main.debug("tunnelStatistics: no provider session")
                result(nil)
                return
            }
            guard session.status == .connected else {
                Logger.main.debug("tunnelStatistics: tunnel is not connected")
                result(nil)
                return
            }

            // Asks WireGuardTunnelProvider for the runtime configuration, returned
            // as UAPI text. Parsed on the Dart side.
            send(WireGuardProviderMessage.runtimeConfiguration.data, to: session, timeout: 2) {
                outcome in
                switch outcome {
                case .success(let reply):
                    result(reply.flatMap { String(data: $0, encoding: .utf8) })
                case .failure(let error):
                    Logger.main.error("tunnelStatistics: \(error.localizedDescription)")
                    result(nil)
                }
            }
        case "checkTunnelConfiguration":
            guard let args = call.arguments as? [String: Any],
                let bundleId = args["bundleId"] as? String, !bundleId.isEmpty
            else {
                result(
                    nativeFlutterError(message: "required argument: 'bundleId'")
                )
                return
            }
            guard let args = call.arguments as? [String: Any],
                let tunnelName = args["tunnelName"] as? String,
                !tunnelName.isEmpty
            else {
                result(
                    nativeFlutterError(
                        message: "required argument: 'tunnelName'")
                )
                return
            }
            Task {
                do {
                    let manager = try await checkTunnelConfiguration(
                        bundleId: bundleId, tunnelName: tunnelName)
                    if let vpnManager = manager {
                        self.vpnManager = vpnManager
                        Logger.main.debug("Tunnel is set up and existing")
                        result(true)
                    } else {
                        Logger.main.debug("Tunnel is not set up")
                        result(false)
                    }
                } catch {
                    // Reported as an error, never as `false`: a read that failed
                    // is not a missing configuration, and callers treat `false`
                    // as "the user has not granted permission".
                    Logger.main.error(
                        "Error checking tunnel configuration: \(error)")
                    result(
                        nativeFlutterError(
                            message:
                                "could not check tunnel configuration: \(error.localizedDescription)"
                        ))
                }
            }
        case "removeTunnelConfiguration":
            guard let args = call.arguments as? [String: Any],
                let bundleId = args["bundleId"] as? String, !bundleId.isEmpty,
                let tunnelName = args["tunnelName"] as? String,
                !tunnelName.isEmpty
            else {
                result(
                    nativeFlutterError(
                        message:
                            "required arguments: 'bundleId' and 'tunnelName'"))
                return
            }
            Task {
                do {
                    try await removeTunnelConfiguration(
                        bundleId: bundleId, tunnelName: tunnelName)
                    result(true)
                } catch {
                    result(
                        nativeFlutterError(
                            message:
                                "Error removing tunnel configuration: \(error.localizedDescription)"
                        ))
                }
            }

        default:
            result(FlutterMethodNotImplemented)
        }
    }

    /// Covers resolving the endpoint and up to 5 s of new network settings in the extension.
    private static let switchTimeout: TimeInterval = 15

    /// Sends `message` to the tunnel extension and reports its reply exactly once,
    /// on the main queue. An extension that never replies would otherwise leave
    /// the Dart future pending forever, so silence past `timeout` is a failure.
    private func send(
        _ message: Data, to session: NETunnelProviderSession, timeout: TimeInterval,
        completion: @escaping (Result<Data?, Error>) -> Void
    ) {
        // Both the reply and the timeout hop to the main queue, so this flag
        // is only ever touched there — calling `result` twice trips a
        // Flutter assertion.
        var didRespond = false
        // Cancelled once a reply lands; GCD still holds it until the deadline.
        var deadline: DispatchWorkItem?
        let respond: (Result<Data?, Error>) -> Void = { outcome in
            DispatchQueue.main.async {
                guard !didRespond else { return }
                didRespond = true
                // cancel() alone leaves the work item — and through it this
                // closure and the consumed FlutterResult — retained by the
                // captured box, so drop the reference to break the cycle.
                deadline?.cancel()
                deadline = nil
                completion(outcome)
            }
        }
        deadline = DispatchWorkItem {
            respond(.failure(NoReplyError()))
        }

        do {
            try session.sendProviderMessage(message) { reply in
                respond(.success(reply))
            }
            DispatchQueue.main.asyncAfter(deadline: .now() + timeout, execute: deadline!)
        } catch {
            respond(.failure(error))
        }
    }

    func setupProviderManager(bundleId: String, tunnelName: String) async throws
        -> NETunnelProviderManager
    {
        let mgrs = try await NETunnelProviderManager.loadAllFromPreferences()
        let existingMgr = mgrs.first(where: {
            ($0.protocolConfiguration as? NETunnelProviderProtocol)?
                .providerBundleIdentifier == bundleId
        })
        let mgr = existingMgr ?? NETunnelProviderManager()

        try await configureManager(
            mgr: mgr, bundleId: bundleId, tunnelName: tunnelName)

        return mgr
    }

    func configureManager(
        mgr: NETunnelProviderManager, bundleId: String, tunnelName: String
    ) async throws {
        mgr.localizedDescription = tunnelName
        let proto = NETunnelProviderProtocol()
        proto.providerBundleIdentifier = bundleId
        proto.serverAddress = ""  // must be non-null
        mgr.protocolConfiguration = proto
        mgr.isEnabled = true

        try await mgr.saveToPreferences()
        try await mgr.loadFromPreferences()
    }

    func isVpnManagerConfigured(bundleId: String, tunnelName: String)
        async throws -> NETunnelProviderManager?
    {
        // Load all managers from preferences
        let mgrs = try await NETunnelProviderManager.loadAllFromPreferences()
        if let existingMgr = mgrs.first(where: {
            ($0.protocolConfiguration as? NETunnelProviderProtocol)?
                .providerBundleIdentifier == bundleId
        }) {
            return existingMgr
        }
        return nil
    }

    /// Read-only lookup of the tunnel configuration.
    ///
    /// Deliberately does not call `configureManager`: that saves to the
    /// NetworkExtension preferences, and two checks overlapping — which the
    /// host app does at launch and on connect — make the second save fail with
    /// `NEVPNError.configurationStale`. `setupTunnel` owns configuring.
    func checkTunnelConfiguration(bundleId: String, tunnelName: String)
        async throws -> NETunnelProviderManager?
    {
        try await isVpnManagerConfigured(bundleId: bundleId, tunnelName: tunnelName)
    }

    func removeTunnelConfiguration(bundleId: String, tunnelName: String)
        async throws
    {
        let mgrs = try await NETunnelProviderManager.loadAllFromPreferences()
        if let existingMgr = mgrs.first(where: {
            ($0.protocolConfiguration as? NETunnelProviderProtocol)?
                .providerBundleIdentifier == bundleId
                && $0.localizedDescription == tunnelName
        }) {
            try await withCheckedThrowingContinuation {
                (continuation: CheckedContinuation<Void, Error>) in
                existingMgr.removeFromPreferences { error in
                    if let error = error {
                        Logger.main.error(
                            "Error removing tunnel configuration: \(error)")
                        continuation.resume(throwing: error)
                    } else {
                        Logger.main.debug(
                            "Tunnel configuration removed successfully")
                        self.vpnManager = nil
                        continuation.resume(returning: ())
                    }
                }
            }
        } else {
            Logger.main.debug("Tunnel configuration not found")
            throw NSError(
                domain: "WireguardDartPlugin", code: 404,
                userInfo: [
                    NSLocalizedDescriptionKey: "Tunnel configuration not found"
                ])
        }
    }
}

private struct NoReplyError: LocalizedError {
    var errorDescription: String? { "timed out waiting for the tunnel extension" }
}
