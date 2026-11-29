package android.webkit;

// The WebView proxy relay (runtime/java/android/webkit/WinApkProxyRelay.java) on a plain JVM, against sites and a
// proxy on loopback: straight out it opens CONNECT tunnels and passes plain http requests by path with the proxy
// headers dropped; with the app's proxy set it hands the browser's bytes to that proxy as they are.
//   javac -d out runtime/java/android/webkit/WinApkProxyRelay.java windows/test/java/WinApkProxyRelayTest.java
//   java -cp out android.webkit.WinApkProxyRelayTest

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.InetAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.nio.charset.StandardCharsets;
import java.util.concurrent.CompletableFuture;

public class WinApkProxyRelayTest {
    static int failed;

    static void check(String what, boolean ok, Object got) {
        System.out.println((ok ? "ok   " : "FAIL ") + what + (ok ? "" : ": " + got));
        if (!ok) failed++;
    }

    /** A one-connection server: `answer` gets the bytes received up to a blank line and returns what to send back. */
    static ServerSocket site(java.util.function.Function<String, String> answer, CompletableFuture<String> seen) throws IOException {
        ServerSocket s = new ServerSocket(0, 8, InetAddress.getLoopbackAddress());
        Thread t = new Thread(() -> {
            try (Socket c = s.accept()) {
                String head = until(c.getInputStream(), answer == null ? "\n" : "\r\n\r\n");
                seen.complete(head);
                // null answer: an echo of one line (a site at the end of a tunnel)
                c.getOutputStream().write((answer == null ? head : answer.apply(head)).getBytes(StandardCharsets.ISO_8859_1));
            } catch (IOException e) {
                seen.completeExceptionally(e);
            }
        });
        t.setDaemon(true);
        t.start();
        return s;
    }

    static String until(InputStream in, String end) throws IOException {
        ByteArrayOutputStream b = new ByteArrayOutputStream();
        for (int c; (c = in.read()) >= 0; ) {
            b.write(c);
            if (b.toString(StandardCharsets.ISO_8859_1).endsWith(end)) break;
        }
        return b.toString(StandardCharsets.ISO_8859_1);
    }

    static String all(InputStream in) throws IOException { return new String(in.readAllBytes(), StandardCharsets.ISO_8859_1); }

    public static void main(String[] args) throws Exception {
        int relay;
        try (ServerSocket probe = new ServerSocket(0)) { relay = probe.getLocalPort(); }
        WinApkProxyRelay.start(relay);

        // Straight out, a tunnel: 200, then the bytes go both ways
        CompletableFuture<String> seen = new CompletableFuture<>();
        ServerSocket tls = site(null, seen);
        try (Socket c = new Socket("127.0.0.1", relay)) {
            c.getOutputStream().write(("CONNECT 127.0.0.1:" + tls.getLocalPort() + " HTTP/1.1\r\nHost: x\r\n\r\n").getBytes());
            String reply = until(c.getInputStream(), "\r\n\r\n");
            check("CONNECT is answered 200", reply.startsWith("HTTP/1.1 200"), reply);
            c.getOutputStream().write("ping\n".getBytes());
            check("the tunnel carries bytes both ways", until(c.getInputStream(), "\n").equals("ping\n"), null);
        }

        // Straight out, plain http: the path only, no proxy headers, Connection: close
        seen = new CompletableFuture<>();
        ServerSocket web = site(h -> "HTTP/1.1 200 OK\r\nConnection: close\r\n\r\nhi", seen);
        try (Socket c = new Socket("127.0.0.1", relay)) {
            c.getOutputStream().write(("GET http://127.0.0.1:" + web.getLocalPort() + "/a/b?c=1 HTTP/1.1\r\nHost: x\r\n"
                    + "Proxy-Connection: keep-alive\r\nAccept: */*\r\n\r\n").getBytes());
            String head = seen.get();
            check("the request goes by its path", head.startsWith("GET /a/b?c=1 HTTP/1.1\r\n"), head);
            check("proxy headers dropped, other headers kept, the site closes after answering",
                    !head.contains("Proxy-Connection") && head.contains("Accept: */*") && head.contains("Connection: close"), head);
            check("the answer comes back whole", all(c.getInputStream()).endsWith("\r\n\r\nhi"), null);
        }

        // The app's proxy: the browser's request reaches it as it was sent
        seen = new CompletableFuture<>();
        ServerSocket proxy = site(h -> "HTTP/1.1 200 Connection Established\r\n\r\n", seen);
        WinApkProxyRelay.set("127.0.0.1", proxy.getLocalPort());
        try (Socket c = new Socket("127.0.0.1", relay)) {
            c.getOutputStream().write("CONNECT example.com:443 HTTP/1.1\r\nHost: example.com:443\r\n\r\n".getBytes());
            check("the app's proxy gets the CONNECT as it was", seen.get().equals("CONNECT example.com:443 HTTP/1.1\r\nHost: example.com:443\r\n\r\n"), seen.getNow(null));
            check("and its answer comes back", until(c.getInputStream(), "\r\n\r\n").startsWith("HTTP/1.1 200"), null);
        }
        WinApkProxyRelay.set(null, 0);

        check("a v6 CONNECT target", WinApkProxyRelay.address("[::1]:8443").getPort() == 8443
                && WinApkProxyRelay.address("[::1]:8443").getAddress().isLoopbackAddress(), WinApkProxyRelay.address("[::1]:8443"));
        System.out.println(failed == 0 ? "ALL PASSED" : failed + " FAILED");
        System.exit(failed == 0 ? 0 : 1);
    }
}
