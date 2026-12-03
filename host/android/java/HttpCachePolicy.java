package local.ios.host;

import java.net.HttpURLConnection;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.Date;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.TimeZone;

/* A private HTTP cache: exact effective request headers identify variants.
 * Unknown freshness uses network validation; partial bodies are never stored. */
final class HttpCachePolicy {
    static Map<String,String> fields(String[] pairs,int start) {
        Map<String,String> result=new LinkedHashMap<>();
        for(int i=start;i+1<pairs.length;i+=2)if(pairs[i]!=null && pairs[i+1]!=null){
            String name=pairs[i].toLowerCase(Locale.ROOT),old=result.get(name);
            result.put(name,old==null ? pairs[i+1] : old+", "+pairs[i+1]);
        }return result;
    }
    static String[] pairs(Map<String,String> fields) {
        List<String> result=new ArrayList<>();for(Map.Entry<String,String> field:fields.entrySet()){result.add(field.getKey());result.add(field.getValue());}return result.toArray(new String[0]);
    }
    static Map<String,String> directives(String text) {
        Map<String,String> result=new LinkedHashMap<>();if(text==null)return result;
        // Quoted extension values can contain commas; preserve their boundaries.
        boolean quoted=false;int begin=0;
        for(int i=0;i<=text.length();++i){
            if(i<text.length() && text.charAt(i)=='"')quoted=!quoted;
            if(i<text.length() && (quoted || text.charAt(i)!=','))continue;
            String part=text.substring(begin,i).trim();begin=i+1;int equals=part.indexOf('=');
            String key=(equals<0 ? part : part.substring(0,equals)).trim().toLowerCase(Locale.ROOT);
            String value=equals<0 ? "" : part.substring(equals+1).trim();
            if(value.length()>=2 && value.startsWith("\"") && value.endsWith("\""))value=value.substring(1,value.length()-1);
            // Conflicting duplicate directives are conservatively invalidated.
            if(result.containsKey(key) && !result.get(key).equals(value))value="invalid";
            if(!key.isEmpty())result.put(key,value);
        }return result;
    }
    static long seconds(String value,long missing) {
        if(value==null)return missing;
        try{if(!value.matches("[0-9]+"))return 0;long parsed=Long.parseLong(value);return Math.min(parsed,Long.MAX_VALUE/1000)*1000;}
        catch(NumberFormatException invalid){return 0;}
    }
    static long date(String value) {
        if(value==null)return -1;
        for(String pattern:new String[]{"EEE, dd MMM yyyy HH:mm:ss zzz","EEEE, dd-MMM-yy HH:mm:ss zzz","EEE MMM d HH:mm:ss yyyy"}){
            SimpleDateFormat parser=new SimpleDateFormat(pattern,Locale.US);parser.setTimeZone(TimeZone.getTimeZone("GMT"));parser.setLenient(false);
            java.text.ParsePosition position=new java.text.ParsePosition(0);Date parsed=parser.parse(value,position);
            if(parsed!=null && position.getIndex()==value.length())return parsed.getTime();
        }return -1;
    }
    static boolean eligible(String method,long bodyLength,Map<String,String> request) {
        return (method.equals("GET") || method.equals("HEAD")) && bodyLength==-2 && !request.containsKey("range") &&
            !request.containsKey("if-range") && !request.containsKey("if-match") && !request.containsKey("if-unmodified-since") &&
            !request.containsKey("if-none-match") && !request.containsKey("if-modified-since");
    }
    static boolean reusable(int policy,Map<String,String> request,String[] cached,long now) {
        if(cached==null || policy==1 || policy==4)return false;
        Map<String,String> headers=fields(cached,6),response=directives(headers.get("cache-control")),asked=directives(request.get("cache-control"));
        if(response.containsKey("no-store") || asked.containsKey("no-store") || "*".equals(headers.get("vary")))return false;
        if(policy==2 || policy==3)return true;
        if(policy==5 || response.containsKey("no-cache") || asked.containsKey("no-cache") || "no-cache".equalsIgnoreCase(request.get("pragma")))return false;
        long stored;try{stored=Long.parseLong(cached[5]);}catch(NumberFormatException invalid){return false;}
        if(stored<=0 || stored>now)return false;
        long date=date(headers.get("date")),expires=date(headers.get("expires"));
        long lifetime=seconds(response.get("max-age"),expires>=0 ? Math.max(0,expires-(date>=0 ? date : stored)) : -1);
        if(lifetime<0)return false;
        long apparent=date>=0 ? Math.max(0,stored-date) : 0;
        long initial=Math.max(apparent,seconds(headers.get("age"),0));
        long resident=now-stored,age=initial>Long.MAX_VALUE-resident ? Long.MAX_VALUE : initial+resident;
        if(asked.containsKey("max-age"))lifetime=Math.min(lifetime,seconds(asked.get("max-age"),0));
        long minFresh=seconds(asked.get("min-fresh"),0);
        if(age<lifetime && minFresh<=lifetime-age)return true;
        if(age>=lifetime && asked.containsKey("max-stale") && !response.containsKey("must-revalidate")){
            String allowed=asked.get("max-stale");return allowed.isEmpty() || age-lifetime<=seconds(allowed,0);
        }return false;
    }
    static boolean conditional(HttpURLConnection connection,Map<String,String> request,String[] cached,int policy) {
        if(cached==null || policy==1 || policy==4)return false;
        Map<String,String> headers=fields(cached,6),directives=directives(headers.get("cache-control"));
        if(directives.containsKey("no-store") || directives(request.get("cache-control")).containsKey("no-store") || "*".equals(headers.get("vary")))return false;
        String tag=headers.get("etag"),modified=headers.get("last-modified");
        if(tag!=null){connection.setRequestProperty("If-None-Match",tag);return true;}
        if(modified!=null){connection.setRequestProperty("If-Modified-Since",modified);return true;}return false;
    }
    static boolean storable(String method,int status,Map<String,String> request,String[] fields) {
        if(!method.equals("GET") && !method.equals("HEAD"))return false;
        Map<String,String> headers=fields(fields,0),control=directives(headers.get("cache-control"));
        if(control.containsKey("no-store") || directives(request.get("cache-control")).containsKey("no-store") || "*".equals(headers.get("vary")) || headers.containsKey("content-range"))return false;
        return status==200 || status==203 || status==204 || status==300 || status==301 || status==308 || status==404 || status==405 || status==410 || status==414 || status==501;
    }
    static String[] revalidated(String[] cached,String[] network,long now) {
        Map<String,String> merged=fields(cached,6),fresh=fields(network,0);
        fresh.remove("content-length");fresh.remove("content-encoding");fresh.remove("transfer-encoding");
        merged.putAll(fresh);merged.remove("warning");
        if(!fresh.containsKey("date")){
            SimpleDateFormat format=new SimpleDateFormat("EEE, dd MMM yyyy HH:mm:ss 'GMT'",Locale.US);format.setTimeZone(TimeZone.getTimeZone("GMT"));merged.put("date",format.format(new Date(now)));
        }
        if(!fresh.containsKey("age"))merged.put("age","0");return pairs(merged);
    }
}
