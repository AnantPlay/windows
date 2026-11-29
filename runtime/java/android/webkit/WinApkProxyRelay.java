package android.webkit;

import java.io.BufferedInputStream;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.net.URI;
import java.nio.charset.StandardCharsets;
import java.util.Collections;
import java.util.HashSet;
import java.util.Locale;
import java.util.Set;
import java.util.concurrent.atomic.AtomicInteger;

/**
 * The proxy an app sets for its WebViews (androidx.webkit's ProxyController, SupportLibReflectionUtil), on WebView2
 * (AnantPlay for Windows, 2026-11-29).
 *
 * WebView2 takes its proxy once, when its environment starts, while an app changes it whenever it likes: AnantPlay
 * sends pages through WARP, straight out for a site WARP cannot reach, and drops the proxy when WARP stops. Without it
 * the pages left from the PC's own address and the player from WARP's, and stream servers refused the player.
 *
 * So the program that starts the runtime (AnantPlay.exe) points WebView2 at this relay for good
 * (WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS=--proxy-server=...) and passes its port as WINAPK_WEBVIEW_PROXY_PORT. Each
 * connection goes to the proxy the app set last, or straight to the site when none is set (a CONNECT tunnel, or one
 * plain http request). A change closes the connections open so far, so the page's next requests take the new way.
 * The app's bypass list is not applied here: the --proxy-bypass-list that comes with --proxy-server keeps local
 * addresses off the relay.
 */
final class WinApkProxyRelay {
    static final int PORT = port();
    private static volatile InetSocketAddress upstream;   // the app's proxy; null: straight to the site
    private static final Set<Socket> open = Collections.synchronizedSet(new HashSet<>());
    private static boolean started;

    private WinApkProxyRelay() {}

    private static int port() {
        try { return Integer.parseInt(System.getenv("WINAPK_WEBVIEW_PROXY_PORT")); } catch (RuntimeException e) { return 0; }
    }

    static boolean enabled() { return PORT > 0; }

    /** Listens on the port, once; before the first WebView (WebView's class initializer). */
    static void start() { if (enabled()) start(PORT); }

    static synchronized void start(int port) {
        if (started) return;
        started = true;
        final ServerSocket listen;
        try {
            listen = new ServerSocket(port, 64, InetAddress.getLoopbackAddress());
        } catch (IOException e) {
            System.err.println("[webview] proxy relay: port " + port + " not available, pages will not load: " + e);
            return;
        }
        System.err.println("[webview] proxy relay on 127.0.0.1:" + port);
        thread("webview-proxy", () -> {
            while (true) {
                try {
                    Socket c = listen.accept();
                    thread("webview-proxy-conn", () -> serve(c));
                } catch (IOException e) {
                    System.err.println("[webview] proxy relay: " + e);
                }
            }
        });
    }

    /** The app's proxy (host null: none). */
    static void set(String host, int port) {
        upstream = host == null ? null : new InetSocketAddress(host, port);
        Socket[] all;
        synchronized (open) {
            all = open.toArray(new Socket[0]);
            open.clear();
        }
        for (Socket s : all) close(s);
    }

    private static void serve(Socket client) {
        Socket server = new Socket();
        open.add(client);
        open.add(server);
        try {
            InputStream in = new BufferedInputStream(client.getInputStream());
            InetSocketAddress up = upstream;
            if (up != null) {
                server.connect(up, 15000);   // the app's proxy reads the browser's request as it is
            } else {
                String head = readHead(in);
                if (head == null) { closeBoth(client, server); return; }
                int eol = head.indexOf("\r\n");
                String[] line = head.substring(0, eol).split(" ");
                if (line.length != 3) { closeBoth(client, server); return; }
                if (line[0].equalsIgnoreCase("CONNECT")) {
                    server.connect(address(line[1]), 15000);
                    client.getOutputStream().write("HTTP/1.1 200 Connection Established\r\n\r\n".getBytes(StandardCharsets.ISO_8859_1));
                } else {
                    // One request to the site, its path only; the site closes after answering, and so does the browser's
                    // connection here, so a next request (maybe for another site) comes on a new one.
                    URI uri = new URI(line[1]);
                    server.connect(new InetSocketAddress(uri.getHost(), uri.getPort() > 0 ? uri.getPort() : 80), 15000);
                    String path = uri.getRawPath() == null || uri.getRawPath().isEmpty() ? "/" : uri.getRawPath();
                    StringBuilder h = new StringBuilder(line[0]).append(' ').append(path);
                    if (uri.getRawQuery() != null) h.append('?').append(uri.getRawQuery());
                    h.append(' ').append(line[2]).append("\r\n");
                    for (String header : head.substring(eol + 2).split("\r\n")) {
                        int colon = header.indexOf(':');
                        if (colon <= 0) continue;
                        String name = header.substring(0, colon).trim().toLowerCase(Locale.ROOT);
                        if (name.startsWith("proxy-") || name.equals("connection") || name.equals("keep-alive")) continue;
                        h.append(header).append("\r\n");
                    }
                    h.append("Connection: close\r\n\r\n");
                    server.getOutputStream().write(h.toString().getBytes(StandardCharsets.ISO_8859_1));
                }
            }
            client.setTcpNoDelay(true);
            server.setTcpNoDelay(true);
            AtomicInteger ends = new AtomicInteger();
            thread("webview-proxy-up", () -> pipe(in, server, client, ends));
            pipe(server.getInputStream(), client, server, ends);
        } catch (Exception e) {
            closeBoth(client, server);
        }
    }

    /** Copies until `from` ends, then ends that direction; the second direction to end closes both. */
    private static void pipe(InputStream from, Socket to, Socket fromSocket, AtomicInteger ends) {
        byte[] buf = new byte[32 * 1024];
        try {
            OutputStream out = to.getOutputStream();
            for (int n; (n = from.read(buf)) > 0; ) out.write(buf, 0, n);
            to.shutdownOutput();
        } catch (IOException e) {
            closeBoth(to, fromSocket);
            return;
        }
        if (ends.incrementAndGet() == 2) closeBoth(to, fromSocket);
    }

    /** The request line and headers, up to the blank line; null when the browser hung up first or sent too much. */
    private static String readHead(InputStream in) throws IOException {
        ByteArrayOutputStream b = new ByteArrayOutputStream();
        int state = 0;
        for (int c; (c = in.read()) >= 0; ) {
            b.write(c);
            state = (c == '\r' && (state == 0 || state == 2)) || (c == '\n' && (state == 1 || state == 3)) ? state + 1 : c == '\r' ? 1 : 0;
            if (state == 4) return b.toString(StandardCharsets.ISO_8859_1);
            if (b.size() > 64 * 1024) return null;
        }
        return null;
    }

    /** "host:port" or "[v6]:port" (a CONNECT target). */
    static InetSocketAddress address(String target) {
        int colon = target.lastIndexOf(':');
        String host = colon > target.lastIndexOf(']') ? target.substring(0, colon) : target;
        int port = colon > target.lastIndexOf(']') ? Integer.parseInt(target.substring(colon + 1)) : 443;
        if (host.startsWith("[") && host.endsWith("]")) host = host.substring(1, host.length() - 1);
        return new InetSocketAddress(host, port);
    }

    private static void thread(String name, Runnable r) {
        Thread t = new Thread(r, name);
        t.setDaemon(true);
        t.start();
    }

    private static void closeBoth(Socket a, Socket b) {
        close(a);
        close(b);
    }

    private static void close(Socket s) {
        open.remove(s);
        try { s.close(); } catch (IOException ignored) { }
    }
}
