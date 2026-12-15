// SPDX-License-Identifier: GPL-3.0-only
package app.lunacore.android;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.os.Handler;
import android.os.Looper;
import android.util.LruCache;
import android.widget.ImageView;

import java.io.File;
import java.io.FileOutputStream;
import java.lang.ref.WeakReference;
import java.net.URL;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Comparator;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.LinkedBlockingQueue;
import java.util.concurrent.ThreadPoolExecutor;
import java.util.concurrent.TimeUnit;

/**
 * Poster and avatar loading. Decoded images stay in memory, downloaded bytes are
 * kept in the app cache so the next launch paints the library from disk, and a
 * wide pool fetches the first wall of covers in parallel instead of dropping
 * requests when the queue is short.
 */
final class Artwork {
    private static final LruCache<String, Bitmap> CACHE = new LruCache<>(48 * 1024 * 1024) {
        @Override protected int sizeOf(String url, Bitmap image) { return image.getAllocationByteCount(); }
    };
    private static final ThreadPoolExecutor LOADER = new ThreadPoolExecutor(5, 5, 30, TimeUnit.SECONDS,
        new LinkedBlockingQueue<>(), runnable -> {
            Thread thread = new Thread(runnable, "luna-artwork");
            thread.setDaemon(true);
            return thread;
        });
    private static final ConcurrentHashMap<String, List<WeakReference<ImageView>>> WAITING =
        new ConcurrentHashMap<>();
    private static final ConcurrentHashMap<String, Boolean> LOADING = new ConcurrentHashMap<>();
    private static final Handler MAIN = new Handler(Looper.getMainLooper());
    private static final long CACHE_BYTES = 96L * 1024 * 1024;
    private static final int CACHE_FILES = 360;
    private static volatile boolean pruned;

    static void show(ImageView image, String address) {
        show(image, address, 640);
    }

    static void showBackdrop(ImageView image, String address) {
        show(image, address, 1280);
    }

    static void showAvatar(ImageView image, String address) {
        show(image, address, 256);
    }

    private static void show(ImageView image, String address, int maximum) {
        String source = address == null ? "" : address;
        String key = maximum + ":" + source;
        if (key.equals(image.getTag())) return;
        image.setTag(key);
        image.setImageDrawable(null);
        image.setAlpha(1f);
        if (source.isEmpty()) return;

        Bitmap cached = CACHE.get(key);
        if (cached != null) {
            image.setImageBitmap(cached);
            return;
        }

        List<WeakReference<ImageView>> views = WAITING.computeIfAbsent(key, ignored -> new ArrayList<>());
        synchronized (views) {
            views.add(new WeakReference<>(image));
        }
        if (LOADING.putIfAbsent(key, Boolean.TRUE) != null) return;

        Context context = image.getContext().getApplicationContext();
        LOADER.execute(() -> {
            Bitmap bitmap = CACHE.get(key);
            File file = cacheFile(context, key);
            if (bitmap == null && file != null && file.isFile()) bitmap = decode(file, maximum);
            if (bitmap == null) {
                byte[] bytes = download(source);
                if (bytes != null) {
                    if (file != null) store(file, bytes);
                    bitmap = decode(bytes, maximum);
                }
            }
            LOADING.remove(key);
            if (bitmap == null) {
                WAITING.remove(key);
                return;
            }
            CACHE.put(key, bitmap);
            List<WeakReference<ImageView>> waiting = WAITING.remove(key);
            if (waiting == null) return;
            Bitmap loaded = bitmap;
            MAIN.post(() -> {
                synchronized (waiting) {
                    for (WeakReference<ImageView> reference : waiting) {
                        ImageView view = reference.get();
                        if (view != null && key.equals(view.getTag())) {
                            view.setAlpha(0f);
                            view.setImageBitmap(loaded);
                            view.animate().alpha(1f).setDuration(150).start();
                        }
                    }
                }
            });
        });
    }

    private static byte[] download(String address) {
        try {
            URL url = new URL(address);
            String host = url.getHost().toLowerCase(Locale.ROOT);
            if (!host.endsWith(".media-amazon.com") && !host.endsWith(".images-amazon.com")) return null;
            byte[][] response = AndroidHttp.request("GET", address, "LunaONE", new String[0], new byte[0],
                5000, 12000);
            String status = new String(response[0], java.nio.charset.StandardCharsets.US_ASCII);
            return "200".equals(status) ? response[1] : null;
        } catch (Exception ignored) {
            return null;
        }
    }

    private static Bitmap decode(byte[] bytes, int maximum) {
        if (bytes == null || bytes.length == 0) return null;
        try {
            BitmapFactory.Options probe = new BitmapFactory.Options();
            probe.inJustDecodeBounds = true;
            BitmapFactory.decodeByteArray(bytes, 0, bytes.length, probe);
            if (probe.outWidth < 1 || probe.outHeight < 1) return null;
            BitmapFactory.Options options = new BitmapFactory.Options();
            options.inSampleSize = sample(probe.outWidth, probe.outHeight, maximum);
            return BitmapFactory.decodeByteArray(bytes, 0, bytes.length, options);
        } catch (RuntimeException ignored) {
            return null;
        }
    }

    private static Bitmap decode(File file, int maximum) {
        try {
            BitmapFactory.Options probe = new BitmapFactory.Options();
            probe.inJustDecodeBounds = true;
            BitmapFactory.decodeFile(file.getAbsolutePath(), probe);
            if (probe.outWidth < 1 || probe.outHeight < 1) {
                file.delete();
                return null;
            }
            BitmapFactory.Options options = new BitmapFactory.Options();
            options.inSampleSize = sample(probe.outWidth, probe.outHeight, maximum);
            Bitmap bitmap = BitmapFactory.decodeFile(file.getAbsolutePath(), options);
            if (bitmap == null) file.delete();
            return bitmap;
        } catch (RuntimeException ignored) {
            return null;
        }
    }

    private static int sample(int width, int height, int maximum) {
        int sample = 1;
        while (Math.max(width, height) / sample > maximum) sample *= 2;
        return sample;
    }

    private static File cacheFile(Context context, String key) {
        try {
            File directory = new File(context.getCacheDir(), "artwork");
            if (!directory.exists() && !directory.mkdirs()) return null;
            if (!pruned) prune(directory);
            return new File(directory, Integer.toHexString(key.hashCode()) + "-" + key.length() + ".img");
        } catch (RuntimeException ignored) {
            return null;
        }
    }

    private static void store(File file, byte[] bytes) {
        File temporary = new File(file.getParentFile(), file.getName() + ".tmp");
        try (FileOutputStream stream = new FileOutputStream(temporary)) {
            stream.write(bytes);
        } catch (Exception ignored) {
            temporary.delete();
            return;
        }
        if (!temporary.renameTo(file)) temporary.delete();
    }

    // Keep the disk cache bounded without touching the most recent covers.
    private static synchronized void prune(File directory) {
        if (pruned) return;
        pruned = true;
        try {
            File[] files = directory.listFiles();
            if (files == null) return;
            Arrays.sort(files, Comparator.comparingLong(File::lastModified));
            long total = 0;
            for (File file : files) total += file.length();
            for (File file : files) {
                if (files.length <= CACHE_FILES && total <= CACHE_BYTES) break;
                total -= file.length();
                file.delete();
            }
        } catch (RuntimeException ignored) {
            // A cache is an optimisation; failing to trim it never breaks the UI.
        }
    }

    private Artwork() {}
}
