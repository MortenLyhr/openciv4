// A stand-in for Tailscale's servers, for tests without an account: Tailscale's own test control
// server and relay, on this computer. It prints its address (for oc4link --control), and with
// --login asks for a sign-in as the real one does; any "sign-in address" opened there is let in.
package main

import (
	"flag"
	"fmt"
	"log"
	"net/http"
	"net/http/httptest"
	"os"
	"strings"
	"testing"

	"tailscale.com/net/netns"
	"tailscale.com/tailcfg"
	"tailscale.com/tstest/integration"
	"tailscale.com/tstest/integration/testcontrol"
	"tailscale.com/types/logger"
)

// (what the test helpers need of a test, outside one)
type noTest struct{ testing.TB }

func (noTest) Helper()                   {}
func (noTest) Cleanup(func())            {}
func (noTest) Logf(f string, a ...any)   {}
func (noTest) Errorf(f string, a ...any) { log.Printf(f, a...) }
func (noTest) Fatal(a ...any)            { log.Fatal(a...) }
func (noTest) Fatalf(f string, a ...any) { log.Fatalf(f, a...) }

func main() {
	login := flag.Bool("login", false, "ask for a sign-in")
	flag.Parse()
	netns.SetEnabled(false)
	relay := integration.RunDERPAndSTUN(noTest{}, logger.Discard, "127.0.0.1")
	control := &testcontrol.Server{DERPMap: relay, RequireAuth: *login, MagicDNSDomain: "standin.ts.net",
		DNSConfig: &tailcfg.DNSConfig{Proxied: true}, Logf: logger.Discard}
	control.HTTPTestServer = httptest.NewUnstartedServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if strings.HasPrefix(r.URL.Path, "/auth/") {
			fmt.Fprintln(w, "signed in:", control.CompleteAuth(r.URL.Path))
			return
		}
		control.ServeHTTP(w, r)
	}))
	control.HTTPTestServer.Start()
	fmt.Printf("control %s\nrelay 127.0.0.1:%d\n", control.HTTPTestServer.URL, relay.Regions[1].Nodes[0].DERPPort)
	os.Stdout.Sync()
	select {}
}
