package local.ios.host;

import java.math.BigInteger;
import java.security.*;
import java.security.interfaces.*;
import java.security.spec.*;
import java.util.Arrays;
import javax.crypto.KeyAgreement;

/** Security's external EC representation is X9.63, including Q for private keys. */
final class EcKeys {
    private static final class Private implements PrivateKey {
        final ECPrivateKey key;
        final ECPublicKey publicKey;
        Private(ECPrivateKey key, ECPublicKey publicKey) { this.key=key; this.publicKey=publicKey; }
        public String getAlgorithm() { return "EC"; }
        public String getFormat() { return key.getFormat(); }
        public byte[] getEncoded() { return key.getEncoded(); }
    }
    private static ECParameterSpec parameters(int bits) throws GeneralSecurityException {
        String name=bits==256 ? "secp256r1" : bits==384 ? "secp384r1" : bits==521 ? "secp521r1" : null;
        if(name==null) throw new InvalidKeyException("Unsupported EC curve");
        AlgorithmParameters parameters=AlgorithmParameters.getInstance("EC");
        parameters.init(new ECGenParameterSpec(name));
        return parameters.getParameterSpec(ECParameterSpec.class);
    }
    private static Key unwrap(Key key) { return key instanceof Private ? ((Private)key).key : key; }
    static int bits(Key key) {
        Key value=unwrap(key);
        return value instanceof ECKey ? ((ECKey)value).getParams().getCurve().getField().getFieldSize() : 0;
    }
    static boolean supported(Key key) {
        if(!(unwrap(key) instanceof ECKey)) return false;
        try {
            ECParameterSpec a=((ECKey)unwrap(key)).getParams(),b=parameters(bits(key));
            return a.getCurve().equals(b.getCurve()) && a.getGenerator().equals(b.getGenerator()) &&
                a.getOrder().equals(b.getOrder()) && a.getCofactor()==b.getCofactor();
        } catch(GeneralSecurityException invalid) { return false; }
    }
    private static byte[] fixed(BigInteger value,int size) throws InvalidKeyException {
        byte[] source=value.toByteArray(),result=new byte[size];
        int first=source.length>1 && source[0]==0 ? 1 : 0,length=source.length-first;
        if(value.signum()<0 || length>size) throw new InvalidKeyException("Invalid EC integer");
        System.arraycopy(source,first,result,size-length,length);return result;
    }
    static PublicKey publicKey(Key key) throws GeneralSecurityException {
        if(key instanceof Private) return ((Private)key).publicKey;
        if(key instanceof ECPublicKey && supported(key)) return (PublicKey)key;
        throw new InvalidKeyException("EC public component unavailable");
    }
    static byte[] exportKey(Key key) throws GeneralSecurityException {
        if(!supported(key)) throw new InvalidKeyException("Unsupported EC key");
        ECPublicKey pub=(ECPublicKey)publicKey(key);int size=(bits(key)+7)/8;
        byte[] result=new byte[1+size*(key instanceof Private ? 3 : 2)];result[0]=4;
        System.arraycopy(fixed(pub.getW().getAffineX(),size),0,result,1,size);
        System.arraycopy(fixed(pub.getW().getAffineY(),size),0,result,1+size,size);
        if(key instanceof Private) System.arraycopy(fixed(((Private)key).key.getS(),size),0,result,1+2*size,size);
        return result;
    }
    static Key importKey(byte[] data,boolean privateKey) throws GeneralSecurityException {
        int count=privateKey ? 3 : 2;
        if(data.length<1 || data[0]!=4 || (data.length-1)%count!=0) throw new InvalidKeyException("Invalid X9.63 key");
        int size=(data.length-1)/count,bits=size==32 ? 256 : size==48 ? 384 : size==66 ? 521 : 0;
        ECParameterSpec params=parameters(bits);
        BigInteger x=new BigInteger(1,Arrays.copyOfRange(data,1,1+size)),y=new BigInteger(1,Arrays.copyOfRange(data,1+size,1+size*2));
        BigInteger p=((ECFieldFp)params.getCurve().getField()).getP();
        if(x.compareTo(p)>=0 || y.compareTo(p)>=0 || !y.multiply(y).mod(p).equals(
                x.multiply(x).multiply(x).add(params.getCurve().getA().multiply(x)).add(params.getCurve().getB()).mod(p)))
            throw new InvalidKeyException("EC point is not on the curve");
        KeyFactory factory=KeyFactory.getInstance("EC");
        ECPublicKey pub=(ECPublicKey)factory.generatePublic(new ECPublicKeySpec(new ECPoint(x,y),params));
        if(!privateKey) return pub;
        BigInteger scalar=new BigInteger(1,Arrays.copyOfRange(data,1+size*2,data.length));
        if(scalar.signum()==0 || scalar.compareTo(params.getOrder())>=0) throw new InvalidKeyException("Invalid EC scalar");
        ECPrivateKey priv=(ECPrivateKey)factory.generatePrivate(new ECPrivateKeySpec(scalar,params));
        // Let the crypto provider validate the private/public relationship; do not implement private scalar arithmetic here.
        Signature proof=Signature.getInstance("SHA256withECDSA");byte[] challenge=new byte[32];new SecureRandom().nextBytes(challenge);
        proof.initSign(priv);proof.update(challenge);byte[] signed=proof.sign();
        proof.initVerify(pub);proof.update(challenge);
        if(!proof.verify(signed)) throw new InvalidKeyException("EC components do not match");
        return new Private(priv,pub);
    }
    static byte[][] generatePair(int bits) throws GeneralSecurityException {
        KeyPairGenerator generator=KeyPairGenerator.getInstance("EC");generator.initialize(parameters(bits));
        KeyPair pair=generator.generateKeyPair();
        return new byte[][]{exportKey(pair.getPublic()),exportKey(new Private((ECPrivateKey)pair.getPrivate(),(ECPublicKey)pair.getPublic()))};
    }
    private static byte[] digest(String algorithm,byte[] input) throws GeneralSecurityException {
        int colon=algorithm.lastIndexOf(':');String hash=algorithm.substring(colon+1);
        if(hash.startsWith("SHA")) {
            String name="SHA-"+hash.substring(3);MessageDigest digest=MessageDigest.getInstance(name);
            if(algorithm.contains(":message-")) return digest.digest(input);
            if(input.length!=digest.getDigestLength()) throw new SignatureException("ECDSA digest length mismatch");
        }
        if(input.length==0) throw new SignatureException("Empty ECDSA digest");
        return input;
    }
    static boolean algorithm(String name) {
        return name.equals("algid:sign:ECDSA:RFC4754") || name.matches("algid:sign:ECDSA:digest-(X962|RFC4754)(:SHA(1|224|256|384|512))?") ||
            name.matches("algid:sign:ECDSA:message-(X962|RFC4754):SHA(1|224|256|384|512)");
    }
    private static int length(byte[] data,int[] position) throws SignatureException {
        if(position[0]>=data.length) throw new SignatureException("Truncated DER");
        int size=data[position[0]++]&255;
        if(size==0x81) { if(position[0]>=data.length || (size=data[position[0]++]&255)<128) throw new SignatureException("Noncanonical DER length"); }
        else if(size>=128) throw new SignatureException("Invalid DER length");
        if(size>data.length-position[0]) throw new SignatureException("Truncated DER value");return size;
    }
    private static byte[] raw(byte[] der,int size) throws GeneralSecurityException {
        int[] pos={0};if(der.length==0 || der[pos[0]++]!=0x30) throw new SignatureException("Invalid ECDSA sequence");
        int length=length(der,pos);if(pos[0]+length!=der.length) throw new SignatureException("Trailing ECDSA data");
        byte[] result=new byte[2*size];
        for(int n=0;n<2;n++) {
            if(pos[0]>=der.length || der[pos[0]++]!=2) throw new SignatureException("Invalid ECDSA integer");
            int count=length(der,pos),start=pos[0];
            if(count==0 || (der[start]&128)!=0 || (count>1 && der[start]==0 && (der[start+1]&128)==0)) throw new SignatureException("Noncanonical ECDSA integer");
            byte[] value=fixed(new BigInteger(1,Arrays.copyOfRange(der,start,start+count)),size);pos[0]+=count;
            System.arraycopy(value,0,result,n*size,size);
        }
        if(pos[0]!=der.length) throw new SignatureException("Trailing ECDSA fields");return result;
    }
    private static byte[] der(byte[] raw,int size) throws SignatureException {
        if(raw.length!=2*size) throw new SignatureException("Invalid raw ECDSA signature size");
        byte[] r=new BigInteger(1,Arrays.copyOfRange(raw,0,size)).toByteArray(),s=new BigInteger(1,Arrays.copyOfRange(raw,size,2*size)).toByteArray();
        int length=r.length+s.length+4;byte[] result=new byte[length+(length>=128 ? 3 : 2)];int i=0;
        result[i++]=0x30;if(length>=128) result[i++]=(byte)0x81;result[i++]=(byte)length;
        result[i++]=2;result[i++]=(byte)r.length;System.arraycopy(r,0,result,i,r.length);i+=r.length;
        result[i++]=2;result[i++]=(byte)s.length;System.arraycopy(s,0,result,i,s.length);return result;
    }
    static byte[] sign(Key key,String algorithm,byte[] data) throws GeneralSecurityException {
        if(!(key instanceof Private) || !algorithm(algorithm)) throw new InvalidKeyException("Unsupported EC signing operation");
        Signature signer=Signature.getInstance("NONEwithECDSA");signer.initSign((PrivateKey)unwrap(key));signer.update(digest(algorithm,data));
        byte[] result=signer.sign();return algorithm.contains("RFC4754") ? raw(result,(bits(key)+7)/8) : result;
    }
    static boolean verify(Key key,String algorithm,byte[] data,byte[] signed) throws GeneralSecurityException {
        if(!(key instanceof ECPublicKey) || !supported(key) || !algorithm(algorithm)) throw new InvalidKeyException("Unsupported EC verification operation");
        int size=(bits(key)+7)/8;
        if(algorithm.contains("RFC4754")) signed=der(signed,size);else raw(signed,size);
        Signature verifier=Signature.getInstance("NONEwithECDSA");verifier.initVerify((PublicKey)key);verifier.update(digest(algorithm,data));return verifier.verify(signed);
    }
    static byte[] exchange(Key key,Key peer) throws GeneralSecurityException {
        if(!(key instanceof Private) || !(peer instanceof ECPublicKey) || !supported(peer) || bits(key)!=bits(peer)) throw new InvalidKeyException("Mismatched ECDH keys");
        KeyAgreement agreement=KeyAgreement.getInstance("ECDH");agreement.init(unwrap(key));agreement.doPhase(peer,true);
        byte[] result=agreement.generateSecret();return fixed(new BigInteger(1,result),(bits(key)+7)/8);
    }
}
