package local.ios.host;

import java.io.*;
import java.net.*;
import java.security.GeneralSecurityException;
import java.security.cert.*;
import java.util.*;

/** Direct, complete X.509 CRLs when the platform does not expose a PKIX revocation checker. */
final class CertificateRevocation {
    private static final class Der {
        final byte[] data;int position;final int end;
        Der(byte[] data) { this(data,0,data.length); }
        Der(byte[] data,int start,int end) { this.data=data;position=start;this.end=end; }
        int tag() throws IOException { if(position>=end)throw new IOException("Truncated DER");return data[position]&255; }
        Der read(int tag) throws IOException {
            if(tag()!=tag)throw new IOException("Unexpected DER tag");position++;
            if(position>=end)throw new IOException("Missing DER length");int size=data[position++]&255;
            if(size>=128){int bytes=size&127;if(bytes==0 || bytes>4 || bytes>end-position || data[position]==0)throw new IOException("Invalid DER length");
                long length=0;for(int i=0;i<bytes;i++)length=(length<<8)|(data[position++]&255);if(length<128 || length>Integer.MAX_VALUE)throw new IOException("Invalid DER size");size=(int)length;}
            if(size>end-position)throw new IOException("Truncated DER value");Der value=new Der(data,position,position+size);position+=size;return value;
        }
        void finished() throws IOException { if(position!=end)throw new IOException("Trailing DER fields"); }
    }
    private static List<URL> urls(X509Certificate certificate) throws IOException {
        byte[] extension=certificate.getExtensionValue("2.5.29.31");List<URL> result=new ArrayList<>();if(extension==null)return result;
        Der outer=new Der(extension),octets=outer.read(4),points=octets.read(0x30);outer.finished();octets.finished();
        while(points.position<points.end) {
            Der point=points.read(0x30),name=point.read(0xa0),full=name.read(0xa0);point.finished();name.finished();
            while(full.position<full.end) {
                int tag=full.tag();Der value=full.read(tag);
                if(tag!=0x86)continue;
                for(int i=value.position;i<value.end;i++)if((value.data[i]&255)<33 || (value.data[i]&255)>126)throw new IOException("Invalid CRL URI");
                URL url=new URL(new String(value.data,value.position,value.end-value.position,java.nio.charset.StandardCharsets.US_ASCII));
                if((!url.getProtocol().equals("http") && !url.getProtocol().equals("https")) || url.getUserInfo()!=null || url.getRef()!=null)throw new IOException("Unsupported CRL URI");
                if(result.size()==8)throw new IOException("Too many CRL distribution points");result.add(url);
            }
        }
        return result;
    }
    private static byte[] fetch(URL url) throws IOException {
        HttpURLConnection connection=(HttpURLConnection)url.openConnection();
        connection.setConnectTimeout(5000);connection.setReadTimeout(5000);connection.setInstanceFollowRedirects(false);connection.setUseCaches(false);
        connection.setRequestProperty("Accept","application/pkix-crl");connection.setRequestProperty("Accept-Encoding","identity");
        try {
            if(connection.getResponseCode()!=200)throw new IOException("CRL endpoint did not return success");
            if(connection.getContentLengthLong()>8*1024*1024)throw new IOException("CRL too large");
            try(InputStream input=connection.getInputStream();ByteArrayOutputStream output=new ByteArrayOutputStream()) {
                byte[] buffer=new byte[8192];int read;long deadline=android.os.SystemClock.elapsedRealtime()+10000;
                while((read=input.read(buffer))!=-1) {
                    if(output.size()+read>8*1024*1024 || android.os.SystemClock.elapsedRealtime()>deadline)throw new IOException("CRL download limit");output.write(buffer,0,read);
                }return output.toByteArray();
            }
        } finally { connection.disconnect(); }
    }
    private static int check(X509Certificate certificate,X509Certificate issuer,Date now) {
        List<URL> urls;try { urls=urls(certificate); } catch(IOException unsupported) { return -4; }
        boolean invalid=false;
        for(URL url:urls) {
            byte[] data;try { data=fetch(url); } catch(IOException unavailable) { continue; }
            try {
                ByteArrayInputStream input=new ByteArrayInputStream(data);
                X509CRL crl=(X509CRL)CertificateFactory.getInstance("X.509").generateCRL(input);
                if(input.available()!=0 || !crl.getIssuerX500Principal().equals(issuer.getSubjectX500Principal()) ||
                    crl.getExtensionValue("2.5.29.27")!=null || crl.getExtensionValue("2.5.29.28")!=null || crl.hasUnsupportedCriticalExtension()) { invalid=true;continue; }
                boolean[] usage=issuer.getKeyUsage();if(usage!=null && (usage.length<7 || !usage[6])){invalid=true;continue;}
                crl.verify(issuer.getPublicKey());
                if(crl.getThisUpdate()==null || crl.getNextUpdate()==null || crl.getThisUpdate().after(now) || !crl.getNextUpdate().after(now)){invalid=true;continue;}
                X509CRLEntry entry=crl.getRevokedCertificate(certificate.getSerialNumber());
                if(entry!=null && (entry.hasUnsupportedCriticalExtension() || entry.getCertificateIssuer()!=null))return -4;
                if(entry!=null && !entry.getRevocationDate().after(now))return 0;
                return 1;
            } catch(GeneralSecurityException invalidResponse) { invalid=true; }
        }
        return invalid ? 0 : -1;
    }
    static int evaluate(PKIXCertPathBuilderResult path,int flags) {
        // OCSP-only cannot be fulfilled by a CRL. The caller must see an unsupported result.
        if((flags&2)==0)return -4;
        List<? extends java.security.cert.Certificate> chain=path.getCertPath().getCertificates();
        if(chain.size()>20 || path.getTrustAnchor().getTrustedCert()==null)return -4;
        Date now=new Date();
        for(int i=0;i<chain.size();i++) {
            X509Certificate issuer=i+1<chain.size() ? (X509Certificate)chain.get(i+1) : path.getTrustAnchor().getTrustedCert();
            int result=check((X509Certificate)chain.get(i),issuer,now);
            if(result==0 || result==-4)return result;
            if(result==-1 && (flags&8)!=0)return 0;
        }return 1;
    }
}
