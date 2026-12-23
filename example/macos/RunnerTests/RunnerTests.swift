import NetworkExtension
import WireGuardKit
import XCTest

#if os(iOS)
  import Flutter
#else
  import FlutterMacOS
#endif

@testable import wireguard_dart

/// The plugin's Swift up to where it would reach NetworkExtension.
class RunnerTests: XCTestCase {

  func testGeneratedKeysAreAPair() {
    let keys = call("generateKeyPair") as? [String: String]
    let privateKey = keys?["privateKey"].flatMap { PrivateKey(base64Key: $0) }
    XCTAssertNotNil(privateKey)
    XCTAssertEqual(privateKey?.publicKey.base64Key, keys?["publicKey"])
  }

  func testSetupTunnelNeedsABundleIdAndATunnelName() {
    let incomplete: [[String: Any]?] = [
      nil,
      ["tunnelName": "WireGuard"],
      ["bundleId": "", "tunnelName": "WireGuard"],
      ["bundleId": "network.mysterium.tun"],
      ["bundleId": "network.mysterium.tun", "tunnelName": ""],
    ]
    for arguments in incomplete {
      XCTAssertEqual(errorCode(call("setupTunnel", arguments)), "NATIVE_ERR", "\(String(describing: arguments))")
    }
  }

  // An error, not a reply that never comes: the Dart future must complete.
  func testConnectAndDisconnectBeforeSetupAreErrors() {
    XCTAssertEqual(errorCode(call("connect", ["cfg": "[Interface]"])), "NATIVE_ERR")
    XCTAssertEqual(errorCode(call("connect", [String: Any]())), "NATIVE_ERR")
    XCTAssertEqual(errorCode(call("disconnect")), "NATIVE_ERR")
  }

  func testRemoveTunnelConfigurationNeedsBothArguments() {
    XCTAssertEqual(errorCode(call("removeTunnelConfiguration", ["bundleId": "network.mysterium.tun"])), "NATIVE_ERR")
  }

  func testAnUnknownMethodIsNotImplemented() {
    XCTAssertTrue((call("noSuchMethod") as AnyObject?) === FlutterMethodNotImplemented)
  }

  func testEachTunnelStateKeepsItsOwnName() {
    XCTAssertEqual(ConnectionStatus.fromNEVPNStatus(status: .connecting).string(), "connecting")
    XCTAssertEqual(ConnectionStatus.fromNEVPNStatus(status: .connected).string(), "connected")
    XCTAssertEqual(ConnectionStatus.fromNEVPNStatus(status: .disconnecting).string(), "disconnecting")
    XCTAssertEqual(ConnectionStatus.fromNEVPNStatus(status: .disconnected).string(), "disconnected")
  }

  /// The reply, if `handle` gave one before returning.
  private func call(_ method: String, _ arguments: Any? = nil) -> Any? {
    var reply: Any?
    WireguardDartPlugin().handle(FlutterMethodCall(methodName: method, arguments: arguments)) {
      reply = $0
    }
    return reply
  }

  private func errorCode(_ reply: Any?) -> String? {
    (reply as? FlutterError)?.code
  }
}
