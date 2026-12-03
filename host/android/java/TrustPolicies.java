package local.ios.host;

import java.security.GeneralSecurityException;
import java.security.KeyStore;
import java.security.cert.*;
import java.util.*;
import javax.net.ssl.*;

final class TrustPolicies {
    // 1: accepted, 0: rejected, -4: backend cannot enforce the requested policy.
    static int evaluate(X509Certificate[] chain,X509Certificate[] anchors,boolean anchorsOnly,int flags) {
        if(chain==null || chain.length==0 || (flags&~31)!=0) return 0;
        // Public PKIX has no portable no-network switch. Never promise cache-only evaluation.
        if((flags&16)!=0) return -4;
        try {
            Set<TrustAnchor> roots=new HashSet<>();
            if(anchors!=null) for(X509Certificate anchor:anchors) roots.add(new TrustAnchor(anchor,null));
            if(!anchorsOnly) {
                TrustManagerFactory factory=TrustManagerFactory.getInstance(TrustManagerFactory.getDefaultAlgorithm());factory.init((KeyStore)null);
                for(TrustManager manager:factory.getTrustManagers()) if(manager instanceof X509TrustManager)
                    for(X509Certificate anchor:((X509TrustManager)manager).getAcceptedIssuers()) roots.add(new TrustAnchor(anchor,null));
            }
            if(roots.isEmpty()) return 0;
            chain[0].checkValidity();
            for(TrustAnchor root:roots) if(chain[0].equals(root.getTrustedCert())) return 1;
            X509CertSelector leaf=new X509CertSelector();leaf.setCertificate(chain[0]);
            PKIXBuilderParameters parameters=new PKIXBuilderParameters(roots,leaf);parameters.setRevocationEnabled(false);parameters.setMaxPathLength(-1);
            parameters.addCertStore(CertStore.getInstance("Collection",new CollectionCertStoreParameters(Arrays.asList(chain))));
            PKIXCertPathBuilderResult path=(PKIXCertPathBuilderResult)CertPathBuilder.getInstance("PKIX").build(parameters);
            if((flags&3)==0) return 1;
            CertPathValidator validator=CertPathValidator.getInstance("PKIX");
            CertPathChecker candidate;
            try { candidate=validator.getRevocationChecker(); }
            catch(UnsupportedOperationException unsupported) { return CertificateRevocation.evaluate(path,flags); }
            if(!(candidate instanceof PKIXRevocationChecker)) return CertificateRevocation.evaluate(path,flags);
            PKIXRevocationChecker checker=(PKIXRevocationChecker)candidate;
            EnumSet<PKIXRevocationChecker.Option> options=EnumSet.noneOf(PKIXRevocationChecker.Option.class);
            if((flags&3)==2 || ((flags&3)==3 && (flags&4)!=0)) options.add(PKIXRevocationChecker.Option.PREFER_CRLS);
            if((flags&3)!=3) options.add(PKIXRevocationChecker.Option.NO_FALLBACK);
            if((flags&8)==0) options.add(PKIXRevocationChecker.Option.SOFT_FAIL);
            checker.setOptions(options);
            PKIXParameters validation=new PKIXParameters(Collections.singleton(path.getTrustAnchor()));
            validation.setRevocationEnabled(false);validation.addCertPathChecker(checker);validation.addCertStore(parameters.getCertStores().get(0));
            validator.validate(path.getCertPath(),validation);return 1;
        } catch(UnsupportedOperationException unsupported) { return -4; }
        catch(GeneralSecurityException | IllegalArgumentException rejected) { return 0; }
    }
}
