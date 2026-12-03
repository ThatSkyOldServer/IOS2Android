package local.ios.host;

import android.icu.util.Calendar;
import android.icu.util.GregorianCalendar;
import android.icu.util.TimeZone;
import android.icu.util.ULocale;
import java.util.Arrays;
import java.util.Date;

final class CalendarBridge {
    private static final long UNDEFINED = Long.MAX_VALUE;
    private static final long[] UNITS = {4,8,16,32,64,128,2,512,1024,2048,4096,8192,16384,32768};
    private static final int[] FIELDS = {Calendar.YEAR,Calendar.MONTH,Calendar.DATE,Calendar.HOUR_OF_DAY,
        Calendar.MINUTE,Calendar.SECOND,Calendar.ERA,Calendar.DAY_OF_WEEK,Calendar.DAY_OF_WEEK_IN_MONTH,
        -1,Calendar.WEEK_OF_MONTH,Calendar.WEEK_OF_YEAR,Calendar.YEAR_WOY,-1};

    private static GregorianCalendar calendar(String identifier,String zone,int offset,String locale,int first,int minimum) {
        if (!"gregorian".equals(identifier) && !"iso8601".equals(identifier)) throw new IllegalArgumentException("Unsupported calendar");
        TimeZone timezone=offset!=Integer.MIN_VALUE ? TimeZone.getTimeZone("GMT") :
            zone==null ? TimeZone.getDefault() : TimeZone.getTimeZone(zone);
        if(offset!=Integer.MIN_VALUE)timezone.setRawOffset(Math.multiplyExact(offset,1000));
        GregorianCalendar calendar=new GregorianCalendar(timezone,locale==null ? ULocale.getDefault() : ULocale.createCanonical(locale));
        if ("iso8601".equals(identifier)) { calendar.setFirstDayOfWeek(Calendar.MONDAY);calendar.setMinimalDaysInFirstWeek(4); }
        if (first!=0) calendar.setFirstDayOfWeek(first);
        if (minimum!=0) calendar.setMinimalDaysInFirstWeek(minimum);
        return calendar;
    }
    private static int integer(long value) { return Math.toIntExact(value); }
    private static long seconds(double value) {
        if (!Double.isFinite(value) || Math.abs(value)>8.64e12) throw new IllegalArgumentException("Date outside ICU range");
        return (long)Math.floor(value);
    }
    private static long nanos(double value) { return (long)Math.floor((value-Math.floor(value))*1e9); }
    private static long[] instant(long millis,long nanos) {
        long seconds=Math.addExact(Math.floorDiv(millis,1000),Math.floorDiv(nanos,1000000000));
        return new long[]{seconds,Math.floorMod(nanos,1000000000)};
    }
    private static void setInstant(Calendar calendar,double value) { calendar.setTimeInMillis(Math.multiplyExact(seconds(value),1000)); }
    private static long[] compose(Calendar calendar,long[] value,boolean strict) {
        if(value.length>14 && value[14]!=UNDEFINED && value[14]!=0)return null;
        calendar.clear();calendar.setLenient(!strict);
        calendar.set(Calendar.YEAR,value[0]==UNDEFINED ? 1 : integer(value[0]));
        boolean weekDate=value[11]!=UNDEFINED || value[12]!=UNDEFINED;
        if (!weekDate || value[1]!=UNDEFINED || value[2]!=UNDEFINED) {
            calendar.set(Calendar.MONTH,value[1]!=UNDEFINED ? integer(value[1])-1 : value[9]!=UNDEFINED ? (integer(value[9])-1)*3 : 0);
            if(value[2]!=UNDEFINED || (value[8]==UNDEFINED && value[10]==UNDEFINED && !weekDate))calendar.set(Calendar.DATE,value[2]==UNDEFINED ? 1 : integer(value[2]));
        }
        for (int i=3;i<13;i++) if(i!=9 && value[i]!=UNDEFINED) calendar.set(FIELDS[i],integer(value[i]));
        long nano=value[13]==UNDEFINED ? 0 : value[13];
        if(strict && (nano<0 || nano>=1000000000 || (value.length>14 && value[14]!=UNDEFINED && value[14]!=0)))return null;
        long[] result=instant(calendar.getTimeInMillis(),nano);
        if(strict) {
            for(int i=0;i<13;i++)if(value[i]!=UNDEFINED) {
                long actual=i==9 ? calendar.get(Calendar.MONTH)/3+1 : calendar.get(FIELDS[i])+(i==1 ? 1 : 0);
                if(value[i]!=actual)return null;
            }
        }
        return result;
    }
    private static boolean requested(long units,int index) { return (units&UNITS[index])!=0 || (index==11 && (units&256)!=0); }
    private static long[] extract(Calendar calendar,long units,double value) {
        setInstant(calendar,value);long[] result=new long[15];Arrays.fill(result,UNDEFINED);
        for(int i=0;i<14;i++)if(requested(units,i))result[i]=i==9 ? calendar.get(Calendar.MONTH)/3+1 : i==13 ? nanos(value) : calendar.get(FIELDS[i])+(i==1 ? 1 : 0);
        if(requested(units,1))result[14]=0;
        return result;
    }
    private static long[] add(Calendar calendar,long[] value,double start,boolean wrap) {
        setInstant(calendar,start);
        // Larger units precede smaller units; Calendar.add handles DST and month-end clamping.
        int[] order={6,0,12,9,1,11,10,8,2,7,3,4,5};
        for(int i:order)if(value[i]!=UNDEFINED && value[i]!=0) {
            int amount=integer(i==9 ? Math.multiplyExact(value[i],3) : value[i]);
            int field=i==9 ? Calendar.MONTH : FIELDS[i];
            if(wrap)calendar.roll(field,amount);else calendar.add(field,amount);
        }
        return instant(calendar.getTimeInMillis(),Math.addExact(nanos(start),value[13]==UNDEFINED ? 0 : value[13]));
    }
    private static long[] difference(Calendar calendar,long units,double start,double end) {
        setInstant(calendar,start);long[] result=new long[15];Arrays.fill(result,UNDEFINED);
        long endSeconds=seconds(end),startNanos=nanos(start),endNanos=nanos(end);
        // Do not consume a whole second if a fractional remainder points backwards.
        long targetSeconds=endSeconds;
        if(end>start && endNanos<startNanos)--targetSeconds;
        if(end<start && endNanos>startNanos)++targetSeconds;
        Date target=new Date(Math.multiplyExact(targetSeconds,1000));
        int[] order={6,0,12,9,1,11,10,8,2,7,3,4,5};
        for(int i:order)if(requested(units,i)) {
            if(i==9){Calendar probe=(Calendar)calendar.clone();int quarters=probe.fieldDifference(target,Calendar.MONTH)/3;calendar.add(Calendar.MONTH,Math.multiplyExact(quarters,3));result[i]=quarters;}
            else result[i]=calendar.fieldDifference(target,FIELDS[i]);
        }
        if(requested(units,13))result[13]=Math.addExact(Math.multiplyExact(endSeconds-Math.floorDiv(calendar.getTimeInMillis(),1000),1000000000),endNanos-startNanos);
        return result;
    }
    static long[] perform(int action,long units,long options,long[] value,double start,double end,String identifier,String zone,int offset,String locale,int first,int minimum) {
        GregorianCalendar calendar=calendar(identifier,zone,offset,locale,first,minimum);
        if(action==5)return new long[]{calendar.getFirstDayOfWeek(),calendar.getMinimalDaysInFirstWeek()};
        try {
            switch(action) {
            case 0:return compose(calendar,value,false);
            case 1:return extract(calendar,units,start);
            case 2:return add(calendar,value,start,(options&1)!=0);
            case 3:return difference(calendar,units,start,end);
            case 4:return new long[]{compose(calendar,value,true)==null ? 0 : 1};
            default:throw new IllegalArgumentException("Unknown calendar action");
            }
        } catch(IllegalArgumentException | ArithmeticException invalid) { return action==4 ? new long[]{0} : null; }
    }
}
