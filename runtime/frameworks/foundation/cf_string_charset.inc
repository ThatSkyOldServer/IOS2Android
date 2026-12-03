/* Canonical identifiers, code pages and names are derived from Apple's
 * CFStringEncodingDatabase.c. Name mapping does not enable a byte codec. */
struct CFCharsetSpec { uint16_t encoding,codepage;const char *name; };
static const struct CFCharsetSpec cf_charset_specs[]={
    {0x0000,10000,"macintosh"},
    {0x0001,10001,"japanese"},
    {0x0002,10002,"trad-chinese"},
    {0x0003,10003,"korean"},
    {0x0004,10004,"arabic"},
    {0x0005,10005,"hebrew"},
    {0x0006,10006,"greek"},
    {0x0007,10007,"cyrillic"},
    {0x0009,0,"devanagari"},
    {0x000a,0,"gurmukhi"},
    {0x000b,0,"gujarati"},
    {0x000c,0,"oriya"},
    {0x000d,0,"bengali"},
    {0x000e,0,"tamil"},
    {0x000f,0,"telugu"},
    {0x0010,0,"kannada"},
    {0x0011,0,"malayalam"},
    {0x0012,0,"sinhalese"},
    {0x0013,0,"burmese"},
    {0x0014,0,"khmer"},
    {0x0015,10021,"thai"},
    {0x0016,0,"laotian"},
    {0x0017,0,"georgian"},
    {0x0018,0,"armenian"},
    {0x0019,10008,"simp-chinese"},
    {0x001a,0,"tibetan"},
    {0x001b,0,"mongolian"},
    {0x001c,0,"ethiopic"},
    {0x001d,10029,"centraleurroman"},
    {0x001e,0,"vietnamese"},
    {0x0021,0,"symbol"},
    {0x0022,0,"dingbats"},
    {0x0023,10081,"turkish"},
    {0x0024,10082,"croatian"},
    {0x0025,10079,"icelandic"},
    {0x0026,10010,"romanian"},
    {0x0027,0,"celtic"},
    {0x0028,0,"gaelic"},
    {0x008c,0,"farsi"},
    {0x0098,10017,"ukrainian"},
    {0x00ec,0,"inuit"},
    {0x0400,437,NULL},
    {0x0405,737,NULL},
    {0x0406,775,NULL},
    {0x0410,850,NULL},
    {0x0411,851,NULL},
    {0x0412,852,NULL},
    {0x0413,855,NULL},
    {0x0414,857,NULL},
    {0x0415,860,NULL},
    {0x0416,861,NULL},
    {0x0417,862,NULL},
    {0x0418,863,NULL},
    {0x0419,864,NULL},
    {0x041a,865,NULL},
    {0x041b,866,NULL},
    {0x041c,869,NULL},
    {0x041d,874,NULL},
    {0x0420,932,NULL},
    {0x0421,936,NULL},
    {0x0422,949,NULL},
    {0x0423,950,NULL},
    {0x0500,1252,NULL},
    {0x0501,1250,NULL},
    {0x0502,1251,NULL},
    {0x0503,1253,NULL},
    {0x0504,1254,NULL},
    {0x0505,1255,NULL},
    {0x0506,1256,NULL},
    {0x0507,1257,NULL},
    {0x0508,1258,NULL},
    {0x0510,1361,NULL},
    {0x0600,20127,"us-ascii"},
    {0x0628,0,NULL},
    {0x0632,54936,"gb18030"},
    {0x0820,50221,"iso-2022-jp"},
    {0x0821,0,"iso-2022-jp-2"},
    {0x0822,0,"iso-2022-jp-1"},
    {0x0823,0,"iso-2022-jp-3"},
    {0x0830,50227,"iso-2022-cn"},
    {0x0831,0,"iso-2022-cn-ext"},
    {0x0840,50225,"iso-2022-kr"},
    {0x0920,51932,"euc-jp"},
    {0x0930,51936,"gb2312"},
    {0x0931,51950,"euc-tw"},
    {0x0940,51949,"euc-kr"},
    {0x0a01,0,"shift_jis"},
    {0x0a02,20866,"koi8-r"},
    {0x0a03,0,"big5"},
    {0x0a04,0,"roman-latin1"},
    {0x0a05,52936,"hz-gb-2312"},
    {0x0a06,0,"big5-hkscs"},
    {0x0a07,0,"viscii"},
    {0x0a08,21866,"koi8-u"},
    {0x0a09,0,NULL},
    {0x0a10,0,"utf7-imap"},
    {0x0b01,0,"x-nextstep"},
    {0x0c02,37,"ibm037"},
};
static const struct CFCharsetSpec *cf_charset_spec(uint32_t encoding) {
    size_t low=0,high=COUNT(cf_charset_specs);uint16_t key=encoding&0x0fff;
    while(low<high){size_t middle=low+(high-low)/2;uint16_t value=cf_charset_specs[middle].encoding;
        if(key==value)return cf_charset_specs+middle;if(key<value)high=middle;else low=middle+1;}
    return NULL;
}
static int cf_charset_canonical(uint32_t encoding,char *buffer,size_t capacity) {
    const char *name=NULL,*prefix="";uint32_t codepage=0;unsigned family=encoding&0x0f00;
    const struct CFCharsetSpec *spec=cf_charset_spec(encoding);
    switch(family){
        case 0x0100:
            switch(encoding){
                case 0x04000100:name="utf-7";break;case 0x08000100:name="utf-8";break;
                case 0x0100:name="utf-16";break;case 0x10000100:name="utf-16be";break;case 0x14000100:name="utf-16le";break;
                case 0x0c000100:name="utf-32";break;case 0x18000100:name="utf-32be";break;case 0x1c000100:name="utf-32le";break;
            }break;
        case 0x0200:codepage=encoding&0xff;prefix="iso-8859-";break;
        case 0x0400:case 0x0500:codepage=spec ? spec->codepage : 0;prefix=family==0x0400 ? "cp" : "windows-";break;
        default:
            name=spec ? spec->name : NULL;
            if((!family && encoding!=0) || encoding==0x0a04)prefix="x-mac-";
            break;
    }
    if(!codepage && !name)return 0;
    int count=codepage ? snprintf(buffer,capacity,"%s%u",prefix,codepage) : snprintf(buffer,capacity,"%s%s",prefix,name);
    return count>=0 && (size_t)count<capacity;
}
struct CFCharsetName { uint32_t encoding;Word name;struct CFCharsetName *next; };
static struct CFCharsetName *cf_charset_names;
static pthread_mutex_t cf_charset_name_mutex=PTHREAD_MUTEX_INITIALIZER;
static Word cf_encoding_iana(uint32_t encoding) {
    pthread_mutex_lock(&cf_charset_name_mutex);
    for(struct CFCharsetName *item=cf_charset_names;item;item=item->next)if(item->encoding==encoding){
        Word result=item->name;pthread_mutex_unlock(&cf_charset_name_mutex);return result;
    }
    pthread_mutex_unlock(&cf_charset_name_mutex);
    char buffer[100];if(!cf_charset_canonical(encoding,buffer,sizeof(buffer)))return 0;
    struct CFCharsetName *item=malloc(sizeof(*item));if(!item)stop("Allocation failed","CF encoding name");
    *item=(struct CFCharsetName){encoding,copy_string(buffer),NULL};
    pthread_mutex_lock(&cf_charset_name_mutex);
    for(struct CFCharsetName *existing=cf_charset_names;existing;existing=existing->next)if(existing->encoding==encoding){
        Word result=existing->name;pthread_mutex_unlock(&cf_charset_name_mutex);metal_object_release(item->name);free(item);return result;
    }
    item->next=cf_charset_names;cf_charset_names=item;pthread_mutex_unlock(&cf_charset_name_mutex);
    return item->name; /* The system cache owns this Get-rule result. */
}
