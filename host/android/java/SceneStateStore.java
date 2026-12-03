package local.ios.host;

import android.content.Context;
import android.util.AtomicFile;
import android.util.Log;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.UUID;

final class SceneStateStore {
    private final AtomicFile file;

    SceneStateStore(Context context, String identifier) {
        String name = UUID.nameUUIDFromBytes(identifier.getBytes(StandardCharsets.UTF_8)).toString();
        File directory = new File(context.getNoBackupFilesDir(), "scene-restoration");
        file = new AtomicFile(new File(directory, name));
    }

    boolean save(byte[] bytes) {
        if (bytes == null) {
            file.delete();
            return false;
        }
        FileOutputStream out = null;
        try {
            out = file.startWrite();
            out.write(bytes);
            file.finishWrite(out);
            return true;
        } catch (IOException failure) {
            if (out != null) file.failWrite(out);
            Log.w("I2AHost", "Unable to save scene state", failure);
            return file.getBaseFile().isFile();
        }
    }

    byte[] read() {
        try {
            return file.readFully();
        } catch (IOException failure) {
            Log.w("I2AHost", "Unable to read saved scene state", failure);
            return null;
        }
    }

    void discard() { file.delete(); }
}
