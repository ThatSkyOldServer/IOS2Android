package local.ios.host;

import android.text.Layout;
import android.text.SpannedString;
import android.text.StaticLayout;
import android.text.TextPaint;
import android.text.TextUtils;
import android.graphics.Paint;

/* Android offsets are UTF-16 character indices, not glyph indices. */
final class TextKitLayout {
    final StaticLayout layout;
    final int start,visibleLines,end;
    final float padding;
    final double[] metrics;
    TextKitLayout(CharSequence source,int start,float font,float width,float height,float padding,int maximumLines,int lineBreak) {
        if(start<0 || start>source.length() || Float.isNaN(width) || Float.isNaN(height) || width<0 || height<0 || !Float.isFinite(padding) || padding<0 || !Float.isFinite(font) || font<=0 || maximumLines<0 || lineBreak<0 || lineBreak>5 || lineBreak==1 || lineBreak==2)
            throw new IllegalArgumentException("Invalid text container");
        this.start=start;this.padding=padding;
        CharSequence text=new SpannedString(source.subSequence(start,source.length()));
        TextPaint paint=new TextPaint(Paint.ANTI_ALIAS_FLAG);paint.setTextSize(font);
        float available=width-2*padding;
        int limit=Float.isFinite(available) ? Math.max(1,Math.min(1048576,(int)Math.ceil(available))) :
            Math.max(1,Math.min(1048576,(int)Math.ceil(Layout.getDesiredWidth(text,paint))));
        int maximum=maximumLines==0 ? Integer.MAX_VALUE : maximumLines;
        StaticLayout.Builder builder=StaticLayout.Builder.obtain(text,0,text.length(),paint,limit)
            .setIncludePad(false).setUseLineSpacingFromFallbacks(true).setBreakStrategy(Layout.BREAK_STRATEGY_SIMPLE)
            .setHyphenationFrequency(Layout.HYPHENATION_FREQUENCY_NONE).setMaxLines(maximum);
        if(lineBreak>=3){
            if((lineBreak==3 || lineBreak==5) && maximum!=1)throw new IllegalArgumentException("Head/middle truncation requires one line");
            builder.setEllipsizedWidth(limit).setEllipsize(lineBreak==3 ? TextUtils.TruncateAt.START : lineBreak==5 ? TextUtils.TruncateAt.MIDDLE : TextUtils.TruncateAt.END);
        }
        layout=builder.build();int lines=0;
        if(available>0 && height>0)while(lines<layout.getLineCount() && layout.getLineBottom(lines)<=height)++lines;
        visibleLines=lines;
        end=start+(lines==0 ? 0 : layout.getLineEnd(lines-1));
        float left=0,right=0,bottom=0;
        if(lines>0 && text.length()>0){left=Float.POSITIVE_INFINITY;for(int line=0;line<lines;line++){left=Math.min(left,layout.getLineLeft(line));right=Math.max(right,layout.getLineRight(line));}bottom=layout.getLineBottom(lines-1);}
        metrics=new double[]{end,lines,padding+left,0,Math.max(0,right-left),bottom};
    }
    double[] hit(float x,float y) {
        if(visibleLines==0)return new double[]{start,0};
        int line=Math.max(0,Math.min(visibleLines-1,layout.getLineForVertical((int)Math.floor(y))));
        int index=Math.min(end-start,layout.getOffsetForHorizontal(line,x-padding));
        CharSequence text=layout.getText();
        if(index>0 && index<text.length() && Character.isLowSurrogate(text.charAt(index)) && Character.isHighSurrogate(text.charAt(index-1)))--index;
        float fraction=0;
        if(index<end-start){int next=index+Character.charCount(Character.codePointAt(text,index));float a=layout.getPrimaryHorizontal(index),b=layout.getPrimaryHorizontal(next);if(a!=b)fraction=Math.max(0,Math.min(1,(x-padding-a)/(b-a)));}
        return new double[]{start+index,fraction};
    }
}
