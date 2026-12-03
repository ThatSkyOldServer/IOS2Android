package local.ios.host;

import android.content.Context;
import android.content.pm.PackageManager;
import java.io.*;
import java.nio.channels.FileChannel;
import java.nio.channels.FileLock;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.security.GeneralSecurityException;
import java.security.MessageDigest;
import java.util.Iterator;
import org.json.*;

/** Shared file paths require an already provisioned Android UID, not an iOS group name alone. */
final class ApplicationGroups {
    private final Context context;
    private final JSONObject containers,credentials;
    private final ThreadLocal<Lease> keychainLease=new ThreadLocal<>();
    ApplicationGroups(Context context) {
        this.context=context;
        try { containers=new JSONObject(BuildProfile.APPLICATION_GROUPS);credentials=new JSONObject(BuildProfile.KEYCHAIN_GROUPS); }
        catch(JSONException invalid) { throw new IllegalStateException("Invalid application group configuration",invalid); }
    }
    private Context owner(JSONObject groups,String group) throws IOException {
        String name=groups.optString(group,"");if(name.isEmpty()) throw new IOException("Application group is not configured");
        try {
            android.content.pm.ApplicationInfo info=context.getPackageManager().getApplicationInfo(name,0);
            if(info.uid!=android.os.Process.myUid() || context.getPackageManager().checkSignatures(context.getPackageName(),name)!=PackageManager.SIGNATURE_MATCH)
                throw new IOException("Application group owner requires the same Android UID and signature");
            return name.equals(context.getPackageName()) ? context : context.createPackageContext(name,0);
        } catch(PackageManager.NameNotFoundException invalid) { throw new IOException("Application group owner is not installed",invalid); }
    }
    private static String hash(String text) {
        try { byte[] bytes=MessageDigest.getInstance("SHA-256").digest(text.getBytes(StandardCharsets.UTF_8));StringBuilder result=new StringBuilder();for(byte b:bytes)result.append(String.format(java.util.Locale.ROOT,"%02x",b&255));return result.toString(); }
        catch(GeneralSecurityException impossible) { throw new AssertionError(impossible); }
    }
    private File root(JSONObject groups,String name,boolean keychain) throws IOException {
        Context owner=owner(groups,name);File base=(keychain ? owner.getNoBackupFilesDir() : owner.getFilesDir()).getCanonicalFile();
        File root=new File(base,(keychain ? "i2a-keychain-groups/" : "i2a-application-groups/")+hash(name));
        if(!root.mkdirs() && !root.isDirectory()) throw new IOException("Cannot create group directory");
        if(!root.getCanonicalFile().equals(root) || Files.isSymbolicLink(root.toPath())) throw new IOException("Group directory cannot be a symlink");
        return root;
    }
    String container(String name) { try { return root(containers,name,false).getPath(); } catch(IOException denied) { return null; } }
    boolean configured(String name) { return containers.has(name); }
    boolean writable(String path) {
        File target;
        try { target=new File(path).getCanonicalFile(); }
        catch(IOException invalid) { return false; }
        for(Iterator<String> it=containers.keys();it.hasNext();) {
            String name=it.next();
            try {
                File root=root(containers,name,false);
                if(target.getPath().startsWith(root.getPath()+File.separator)) return true;
            } catch(IOException unavailable) { continue; }
        }
        return false;
    }
    boolean keychainAllowed(String group) { try { owner(credentials,group);return true; } catch(IOException denied) { return false; } }
    private static final class Lease implements AutoCloseable {
        final FileChannel channel;
        final FileLock lock;
        final CredentialStore store;
        Lease(FileChannel channel,FileLock lock,CredentialStore store) { this.channel=channel;this.lock=lock;this.store=store; }
        public void close() throws IOException { try { lock.release(); } finally { channel.close(); } }
    }
    void beginKeychain(String group,CredentialStore fallback) throws IOException {
        if(keychainLease.get()!=null) throw new IOException("Reentrant keychain transaction");
        File directory;CredentialStore store;
        // Context paths may contain platform aliases; validate children against
        // the resolved private directory, as shared-group roots already do.
        if(group==null) { directory=context.getNoBackupFilesDir().getCanonicalFile();store=fallback; }
        else {
            Context owner=owner(credentials,group);directory=root(credentials,group,true);
            String scope=owner.getPackageName()+":"+group;
            store=new CredentialStore(context,new File(directory,"credentials.aesgcm"),"i2a.group."+hash(scope),scope.getBytes(StandardCharsets.UTF_8));
        }
        File lockFile=new File(directory,".i2a-keychain.lock");
        if(!lockFile.getCanonicalFile().equals(lockFile.getAbsoluteFile()) || Files.isSymbolicLink(lockFile.toPath())) throw new IOException("Invalid keychain lock path");
        FileChannel channel=new RandomAccessFile(lockFile,"rw").getChannel();
        try { keychainLease.set(new Lease(channel,channel.lock(),store)); }
        catch(IOException | RuntimeException failed) { channel.close();throw failed; }
    }
    CredentialStore keychain() throws IOException { Lease lease=keychainLease.get();if(lease==null)throw new IOException("Missing keychain transaction");return lease.store; }
    void endKeychain() throws IOException { Lease lease=keychainLease.get();keychainLease.remove();if(lease!=null)lease.close(); }
}
