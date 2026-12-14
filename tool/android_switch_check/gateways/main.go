// Two WireGuard gateways and a leak listener for the Android switch check.
//
// Each gateway is a userspace WireGuard peer with its own key and UDP port,
// and answers HTTP on the same inner address with its name, so a client finds
// out which gateway its tunnel ends at. Nothing is forwarded: a packet that
// enters the tunnel for any other address is dropped here.
//
// The leak listener is a plain UDP port on the host. The emulator reaches it
// at 10.0.2.2 only when a packet leaves outside the tunnel.
package main

import (
	"crypto/rand"
	"encoding/base64"
	"encoding/hex"
	"flag"
	"fmt"
	"log"
	"net"
	"net/http"
	"net/netip"
	"os"
	"path/filepath"
	"time"

	"golang.org/x/crypto/curve25519"
	"golang.zx2c4.com/wireguard/conn"
	"golang.zx2c4.com/wireguard/device"
	"golang.zx2c4.com/wireguard/tun/netstack"
)

const (
	gatewayInner = "10.9.0.1"
	clientInner  = "10.9.0.2"
	// The host's loopback as the Android emulator sees it.
	hostFromEmulator = "10.0.2.2"
)

type key [32]byte

func newPrivateKey() key {
	var k key
	if _, err := rand.Read(k[:]); err != nil {
		log.Fatal(err)
	}
	k[0] &= 248
	k[31] = (k[31] & 127) | 64
	return k
}

func (k key) public() key {
	var p key
	curve25519.ScalarBaseMult((*[32]byte)(&p), (*[32]byte)(&k))
	return p
}

func (k key) base64() string { return base64.StdEncoding.EncodeToString(k[:]) }
func (k key) hex() string    { return hex.EncodeToString(k[:]) }

func stamp() string { return time.Now().Format("15:04:05.000") }

func startGateway(name string, port int, private, client key) {
	tun, tnet, err := netstack.CreateNetTUN([]netip.Addr{netip.MustParseAddr(gatewayInner)}, nil, 1280)
	if err != nil {
		log.Fatal(err)
	}
	logger := &device.Logger{
		Verbosef: func(format string, args ...any) {
			fmt.Printf("%s GATEWAY %s %s\n", stamp(), name, fmt.Sprintf(format, args...))
		},
		Errorf: func(format string, args ...any) {
			fmt.Printf("%s GATEWAY %s ERROR %s\n", stamp(), name, fmt.Sprintf(format, args...))
		},
	}
	dev := device.NewDevice(tun, conn.NewDefaultBind(), logger)
	settings := fmt.Sprintf("private_key=%s\nlisten_port=%d\npublic_key=%s\nallowed_ip=%s/32\n",
		private.hex(), port, client.hex(), clientInner)
	if err := dev.IpcSet(settings); err != nil {
		log.Fatal(err)
	}
	if err := dev.Up(); err != nil {
		log.Fatal(err)
	}
	listener, err := tnet.ListenTCP(&net.TCPAddr{Port: 80})
	if err != nil {
		log.Fatal(err)
	}
	go func() {
		log.Fatal(http.Serve(listener, http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
			fmt.Printf("%s GATEWAY %s served %s\n", stamp(), name, r.URL.Path)
			fmt.Fprint(w, name)
		})))
	}()
}

func listenForLeaks(port int) {
	pc, err := net.ListenPacket("udp4", fmt.Sprintf("127.0.0.1:%d", port))
	if err != nil {
		log.Fatal(err)
	}
	go func() {
		buf := make([]byte, 2048)
		for {
			n, _, err := pc.ReadFrom(buf)
			if err != nil {
				log.Fatal(err)
			}
			fmt.Printf("%s PROBE %s\n", stamp(), buf[:n])
		}
	}()
}

// relay forwards UDP from listen to target, dropping what the client sends for hold after its
// first packet: a gateway that is slow to answer, so a switch has to wait for a handshake retry.
func relay(listen, target int, hold time.Duration) {
	loopback := net.IPv4(127, 0, 0, 1)
	front, err := net.ListenUDP("udp4", &net.UDPAddr{IP: loopback, Port: listen})
	if err != nil {
		log.Fatal(err)
	}
	back, err := net.DialUDP("udp4", nil, &net.UDPAddr{IP: loopback, Port: target})
	if err != nil {
		log.Fatal(err)
	}
	clients := make(chan *net.UDPAddr, 1)
	go func() {
		var client *net.UDPAddr
		buf := make([]byte, 65535)
		for {
			n, err := back.Read(buf)
			if err != nil {
				log.Fatal(err)
			}
			select {
			case client = <-clients:
			default:
			}
			if client != nil {
				front.WriteToUDP(buf[:n], client)
			}
		}
	}()
	go func() {
		var first time.Time
		dropped := 0
		buf := make([]byte, 65535)
		for {
			n, from, err := front.ReadFromUDP(buf)
			if err != nil {
				log.Fatal(err)
			}
			if first.IsZero() {
				first = time.Now()
				fmt.Printf("%s RELAY first packet, holding for %v\n", stamp(), hold)
			}
			if time.Since(first) < hold {
				dropped++
				continue
			}
			if dropped > 0 {
				fmt.Printf("%s RELAY released after dropping %d packets\n", stamp(), dropped)
				dropped = 0
			}
			select {
			case clients <- from:
			default:
			}
			back.Write(buf[:n])
		}
	}()
}

func clientConfig(client key, gateway key, port int, allowedIPs string) string {
	return fmt.Sprintf(`[Interface]
PrivateKey = %s
Address = %s/32
DNS = %s

[Peer]
PublicKey = %s
Endpoint = %s:%d
AllowedIPs = %s
PersistentKeepalive = 25
`, client.base64(), clientInner, gatewayInner, gateway.public().base64(), hostFromEmulator, port, allowedIPs)
}

func main() {
	out := flag.String("out", "", "directory the two client configurations are written to")
	portA := flag.Int("port-a", 51821, "UDP port of gateway a")
	portB := flag.Int("port-b", 51822, "UDP port of gateway b")
	leakPort := flag.Int("leak-port", 47000, "UDP port of the leak listener")
	holdB := flag.Duration("hold-b", 0, "how long gateway b ignores the client at first (0: not at all)")
	flag.Parse()
	if *out == "" {
		log.Fatal("-out is required")
	}

	client, a, b := newPrivateKey(), newPrivateKey(), newPrivateKey()
	startGateway("a", *portA, a, client.public())
	if *holdB > 0 {
		startGateway("b", *portB+100, b, client.public())
		relay(*portB, *portB+100, *holdB)
	} else {
		startGateway("b", *portB, b, client.public())
	}
	listenForLeaks(*leakPort)

	// The same addresses on both, written as different routes: a switch must
	// not depend on the two configurations listing the same ones.
	configs := map[string]string{
		"client-a.conf": clientConfig(client, a, *portA, "0.0.0.0/0, ::/0"),
		"client-b.conf": clientConfig(client, b, *portB, "0.0.0.0/1, 128.0.0.0/1, ::/0"),
	}
	for name, body := range configs {
		if err := os.WriteFile(filepath.Join(*out, name), []byte(body), 0o600); err != nil {
			log.Fatal(err)
		}
	}
	fmt.Printf("%s READY\n", stamp())
	select {}
}
