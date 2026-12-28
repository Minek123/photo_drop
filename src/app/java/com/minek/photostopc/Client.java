package com.minek.photostopc;

import java.io.*;
import java.net.*;
import java.nio.charset.StandardCharsets;
import java.security.*;
import java.util.*;
import javax.crypto.Mac;
import javax.crypto.spec.SecretKeySpec;

/** The network side. No Android classes here, so it can be tested on the PC. */
public class Client {
    public interface Item {
        String name();
        long size();
        long mtime();
        InputStream open() throws IOException;
    }
    public interface Progress {
        void show(String text);
    }
    /** An answer from the PC that should be shown to the user as it is. */
    public static class Refused extends IOException {
        Refused(String m) { super(m); }
    }

    private static String hex(byte[] b) {
        StringBuilder s = new StringBuilder();
        for (byte x : b) s.append(String.format(Locale.ROOT, "%02x", x));
        return s.toString();
    }
    private static Mac mac(byte[] key) throws IOException {
        try {
            Mac m = Mac.getInstance("HmacSHA256");
            m.init(new SecretKeySpec(key, "HmacSHA256"));
            return m;
        } catch (GeneralSecurityException e) {
            throw new IOException(e);
        }
    }
    private static byte[] utf8(String s) { return s.getBytes(StandardCharsets.UTF_8); }
    private static String sign(byte[] key, String msg) throws IOException {
        return hex(mac(key).doFinal(utf8(msg)));
    }

    private static String readLine(InputStream in) throws IOException {
        ByteArrayOutputStream b = new ByteArrayOutputStream();
        for (;;) {
            int c = in.read();
            if (c < 0) throw new EOFException("connection closed");
            if (c == '\n') return b.toString("UTF-8");
            if (b.size() > 2000) throw new IOException("answer too long");
            b.write(c);
        }
    }

    /** Sends what the PC doesn't have yet. Returns the text to show at the end. */
    public static String run(String host, int port, String id, String key,
                             List<Item> items, Progress p) throws IOException {
        try (Socket sock = new Socket()) {
            sock.connect(new InetSocketAddress(host, port), 5000);
            sock.setSoTimeout(120000);
            InputStream in = new BufferedInputStream(sock.getInputStream());
            OutputStream out = new BufferedOutputStream(sock.getOutputStream(), 65536);

            byte[] r = new byte[16];
            new SecureRandom().nextBytes(r);
            String cn = hex(r);
            say(out, "HELLO " + id + " " + cn);
            String a = readLine(in);
            if (!a.startsWith("NONCE ")) throw new IOException("this is not photo_drop");
            String tail = "|" + id + "|" + a.substring(6) + "|" + cn;
            byte[] k = utf8(key);
            say(out, "AUTH " + sign(k, "client" + tail));
            a = readLine(in);
            if (a.startsWith("NO ")) throw new Refused(a.substring(3));
            if (!a.equals("OK " + sign(k, "server" + tail)))
                throw new Refused("The computer that answered doesn't know this phone's key. Nothing was sent.");
            byte[] sk = mac(k).doFinal(utf8("session" + tail));

            int seq = 0;
            List<Item> missing = new ArrayList<>();
            for (int i = 0; i < items.size(); i++) {
                if (i % 25 == 0) p.show("Checking " + (i + 1) + " of " + items.size() + "...");
                seq++;
                say(out, "HAS " + header(sk, seq, items.get(i)));
                a = readLine(in);
                if (a.equals("MISSING")) missing.add(items.get(i));
                else if (!a.equals("HAVE " + sign(sk, "have|" + seq))) throw new IOException("unexpected answer: " + a);
            }

            int sent = 0;
            List<String> failed = new ArrayList<>();
            byte[] buf = new byte[262144];
            for (int i = 0; i < missing.size(); i++) {
                Item it = missing.get(i);
                String label = "Sending " + (i + 1) + " of " + missing.size() + "...\n\n" + it.name();
                p.show(label);
                InputStream file;
                try {
                    file = it.open();
                } catch (IOException | RuntimeException e) {
                    failed.add(it.name() + ": cannot read it on the phone");
                    continue;
                }
                try (InputStream f = file) {
                    seq++;
                    say(out, "FILE " + header(sk, seq, it));
                    a = readLine(in);
                    if (a.startsWith("ERR ")) { failed.add(it.name() + ": " + a.substring(4)); continue; }
                    if (a.equals("HAVE " + sign(sk, "have|" + seq))) continue;
                    if (!a.startsWith("SEND ")) throw new IOException("unexpected answer: " + a);
                    long offset = Long.parseLong(a.substring(5));
                    Mac m = mac(sk);
                    m.update(utf8("data|" + seq + "|" + it.size() + "|" + it.mtime() + "|" + hex(utf8(it.name())) + "|"));
                    long done = 0;
                    int lastPct = -1;
                    while (done < it.size()) {
                        int n = f.read(buf, 0, (int) Math.min(buf.length, it.size() - done));
                        if (n < 0) throw new IOException(it.name() + " is shorter than Android said");
                        m.update(buf, 0, n);
                        if (done + n > offset) {
                            int skip = (int) Math.max(0, offset - done);
                            out.write(buf, skip, n - skip);
                        }
                        done += n;
                        int pct = (int) (done * 100 / it.size());
                        if (it.size() > 20_000_000 && pct != lastPct) p.show(label + "\n" + pct + "%");
                        lastPct = pct;
                    }
                    say(out, hex(m.doFinal()));
                    a = readLine(in);
                    if (a.equals("SAVED " + sign(sk, "saved|" + seq))) sent++;
                    else if (a.startsWith("ERR ")) failed.add(it.name() + ": " + a.substring(4));
                    else throw new IOException("unexpected answer: " + a);
                }
            }
            say(out, "BYE");
            if (!failed.isEmpty()) {
                StringBuilder s = new StringBuilder(sent + " sent, " + failed.size() + " NOT sent:\n");
                for (int i = 0; i < Math.min(8, failed.size()); i++) s.append("\n").append(failed.get(i));
                return s.toString();
            }
            if (sent == 0) return "Nothing new.\nThe PC already has all " + items.size() + " files.";
            return "Done, " + sent + (sent == 1 ? " file sent" : " files sent");
        }
    }

    private static String header(byte[] sk, int seq, Item it) throws IOException {
        String f = it.size() + "|" + it.mtime() + "|" + hex(utf8(it.name()));
        return seq + " " + f.replace('|', ' ') + " " + sign(sk, "file|" + seq + "|" + f);
    }
    private static void say(OutputStream out, String line) throws IOException {
        out.write(utf8(line + "\n"));
        out.flush();
    }

    /** Asks the local network where photo_drop is. Returns null if nobody answers. */
    public static String discover(int port) {
        try (DatagramSocket s = new DatagramSocket()) {
            s.setBroadcast(true);
            s.setSoTimeout(800);
            Set<InetAddress> targets = new LinkedHashSet<>();
            targets.add(InetAddress.getByName("255.255.255.255"));
            for (NetworkInterface ni : Collections.list(NetworkInterface.getNetworkInterfaces()))
                if (ni.isUp() && !ni.isLoopback())
                    for (InterfaceAddress ia : ni.getInterfaceAddresses())
                        if (ia.getBroadcast() != null) targets.add(ia.getBroadcast());
            byte[] q = utf8("PHOTO_DROP?");
            for (int attempt = 0; attempt < 3; attempt++) {
                for (InetAddress t : targets)
                    try { s.send(new DatagramPacket(q, q.length, t, port)); } catch (IOException ignored) {}
                try {
                    DatagramPacket a = new DatagramPacket(new byte[64], 64);
                    s.receive(a);
                    if (new String(a.getData(), 0, a.getLength(), StandardCharsets.UTF_8).equals("PHOTO_DROP!"))
                        return a.getAddress().getHostAddress();
                } catch (SocketTimeoutException ignored) {}
            }
        } catch (IOException ignored) {}
        return null;
    }
}
