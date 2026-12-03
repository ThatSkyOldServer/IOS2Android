/* RFC 4122 random UUIDs use the same 16-byte representation on both platforms. */
static void guest_uuid_generate(unsigned char *bytes) {
    arc4random_buf(bytes,16);
    bytes[6]=(bytes[6]&15)|64;
    bytes[8]=(bytes[8]&63)|128;
}
static void guest_uuid_format(const unsigned char *bytes,char *output,const char *digits) {
    for (unsigned i=0;i<16;++i) {
        if (i==4 || i==6 || i==8 || i==10) *output++='-';
        *output++=digits[bytes[i]>>4]; *output++=digits[bytes[i]&15];
    }
    *output=0;
}
static void guest_uuid_unparse_lower(const unsigned char *bytes,char *output) { guest_uuid_format(bytes,output,"0123456789abcdef"); }
static void guest_uuid_unparse_upper(const unsigned char *bytes,char *output) { guest_uuid_format(bytes,output,"0123456789ABCDEF"); }
static int guest_uuid_parse(const char *text,unsigned char *output) {
    if (!text || !output || strlen(text)!=36) return -1;
    unsigned char bytes[16]; size_t at=0;
    for (unsigned i=0;i<16;++i) {
        if (i==4 || i==6 || i==8 || i==10) { if (text[at++]!='-') return -1; }
        unsigned value=0;
        for (unsigned j=0;j<2;++j) {
            unsigned c=(unsigned char)text[at++];
            unsigned n=c>='0' && c<='9' ? c-'0' : c>='a' && c<='f' ? c-'a'+10 : c>='A' && c<='F' ? c-'A'+10 : 16;
            if (n==16) return -1;
            value=value*16+n;
        }
        bytes[i]=(unsigned char)value;
    }
    memcpy(output,bytes,sizeof(bytes)); return 0;
}
static Word resolve_uuid_import(const char *name) {
    if (!strcmp(name,"_uuid_generate") || !strcmp(name,"_uuid_generate_random")) return (Word)guest_uuid_generate;
    if (!strcmp(name,"_uuid_parse")) return (Word)guest_uuid_parse;
    if (!strcmp(name,"_uuid_unparse_lower")) return (Word)guest_uuid_unparse_lower;
    /* Darwin's default format uses uppercase hexadecimal digits. */
    if (!strcmp(name,"_uuid_unparse") || !strcmp(name,"_uuid_unparse_upper")) return (Word)guest_uuid_unparse_upper;
    return 0;
}
