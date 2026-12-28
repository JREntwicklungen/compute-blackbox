// SPDX-License-Identifier: GPL-3.0-only
enum { SEQ_SCREEN=15, SEQ_ORANGE=0xfbe0 };
static char *seq_digits(char *p,unsigned n)
{
    if (n<10) *p++='0';
    return number(p,n);
}

static const char *seq_label(unsigned field,unsigned bank,char *out)
{
    const char *name=(const char *)fx_param(seq.inst->image,field);
    return bank ? fx_label_part(name,bank-1,out) : name;
}

static __attribute__((noinline,minsize)) void sequence_draw(uint32_t now)
{
    static uint32_t updated;
    static unsigned old_resize,old_mode,old_cursor,old_length,old_page;
    static uint16_t old_value[10],old_max[10];
    static uint8_t old_style[10];
    static int old_head;
    static uint8_t old_bank;
    int fresh=ui_screen!=SEQ_SCREEN;
    if (!fresh && !panel_dirty && now-updated<50) return;
    if (!seq_current()) return;
    updated=now;
    ui_screen=SEQ_SCREEN;
    panel_dirty=0;
    const char *title=fx_graph_title(seq.inst);
    // A selector immediately precedes the title. Zero means literal labels.
    const uint8_t *u=fx_ui(seq.inst->image);
    unsigned bank=title && (u[8]&128) ? 1+fx_get(seq.inst,(uint8_t)title[-1]-1) : 0;
    int labels=fresh || bank!=old_bank;
    char name[12];
    unsigned columns=title && seq.capacity<=10 ? seq.capacity : 8;
    unsigned first=seq.cursor/columns*columns;
    unsigned end=first+columns<seq.length ? first+columns : seq.length;
    int clear=fresh;
    uint16_t color=llfx_categories[seq.inst->category].color;
    if (clear) {
        lcd_rect(0,0,240,240,BLK);
        ft_box(125,215,115,"HOME: BACK",&FT_SM,WHT,BLK,1);
    }
    {
        int head=(fx_live.enabled & (1u<<fx_selected)) ? fx_seq_playhead(seq.inst) : -1;
        for (unsigned j=0;j<columns;++j) {
            unsigned x=j*240/columns,w=(j+1)*240/columns-x;
            unsigned k=first+j,style=k>=end ? 0 : k!=seq.cursor ? 1 : seq.mode==SEQ_VALUE ? 3 : 2;
            unsigned f=style ? seq.steps[k] : 0;
            FxControl c=fx_view_control(seq.inst,f);
            unsigned value=style ? fx_display_at(seq.inst,f,k,c) : 0;
            if (k==seq.cursor && (labels || old_cursor!=k || old_value[j]!=value || old_mode!=seq.mode)) {
                char num[8], val[24]={0};
                seq_digits(num,seq.cursor+1);
                control_text(val,seq.inst,f,value,c.unit);
                if (fx_signed_control(seq.inst,f)) {
                    unsigned n=0; while (val[n]) ++n;
                    memcpy(val+n," ST",4);
                }
                const char *choice=fx_panel_choice(seq.inst,f,value,val);
                const char *s=choice ? choice : val;
                uint16_t ink=seq.mode==SEQ_VALUE ? SEQ_ORANGE : color;
                unsigned split=title ? 110 : 70;
                ft_box(0,4,split,title ? seq_label(f,bank,name) : num,
                       title ? &FT_SM : &FT_NM,ink,BLK,1);
                const op_font *face=title ? &FT_SM : ft_width(&FT_NM,s)<=166 ? &FT_NM : &FT_MD;
                if (!title) lcd_rect(split,0,240-split,36,BLK);
                ft_box(split,4,240-split,s,face,WHT,BLK,1);
            }
            if (title && (labels || first!=old_page || !!style!=!!old_style[j])) {
                // Stagger narrow labels so three-digit frequencies fit at 24 px.
                unsigned pad=w<32 ? 10 : 0, left=j ? pad : 0;
                ft_box(x-left,pad && (j&1) ? 21 : 37,w+left+pad,
                       style ? seq_label(f,bank,name) : "",&FT_SM,WHT,BLK,1);
            }
            if (clear || first!=old_page || style!=old_style[j] || value!=old_value[j] || c.max!=old_max[j]) {
                uint16_t bg=style>=2 ? UI_CARD : BLK;
                lcd_rect(x,54,w,147,bg);
                if (style) {
                    const uint8_t *origin=fx_ui_rule(seq.inst,f,UI_ZERO);
                    // Twice the origin keeps a midpoint between two integer values exact.
                    unsigned zero=origin ? 2*fx_u16(origin+6) :
                                  u && u[ui_header(u)+2*f+1]==UI_BIPOLAR ? c.min+fx_control(seq.inst->image,f).max :
                                  fx_signed_control(seq.inst,f) ? 48 : c.unit==LLFX_UNIT_PITCH_ST ? 100 :
                                  (c.unit==LLFX_UNIT_DRY || c.unit==LLFX_UNIT_WET) ? 2*LLFX_LEVEL_UNITY : 2*c.min;
                    unsigned span=c.max-c.min;
                    if (zero>2*c.max) zero=2*c.max;
                    unsigned y=span ? 196-138*(value-c.min)/span : 196;
                    unsigned base=span ? 196-69*(zero-2*c.min)/span : 196;
                    lcd_rect(x,base,w,1,UI_TRACK);
                    uint16_t ink=style==3 ? SEQ_ORANGE : style==2 ? color : (color>>1)&0x7bef;
                    lcd_rect(x+4,y<base ? y : base,w-8,1+(y<base ? base-y : y-base),ink);
                }
            }
            if (first!=old_page || (style && (int)k==head)!=(!clear && old_style[j] && (int)k==old_head))
                lcd_rect(x+3,203,w-6,5,style && (int)k==head ? WHT : BLK);
            old_max[j]=c.max;
            old_style[j]=style;
            old_value[j]=value;
        }
        old_head=head;
        if (clear || first!=old_page || old_length!=seq.length || old_resize!=seq.resizing) {
            if (title && !seq.length_ref && seq.capacity<=columns && ft_width(&FT_SM,title)<=124)
                ft_box(0,215,124,title,&FT_SM,WHT,BLK,1);
            else {
                char text[20];
                char *p=seq_digits(text,first+1); *p++='-';
                p=seq_digits(p,end); memcpy(p," /",3);
                ft_box(0,215,80,text,&FT_SM,WHT,BLK,1);
                seq_digits(text,seq.length);
                ft_box(80,215,39,text,&FT_SM,seq.resizing ? BLK : WHT,seq.resizing ? SEQ_ORANGE : BLK,1);
            }
            old_resize=seq.resizing;
        }
    }
    old_bank=bank;
    old_mode=seq.mode; old_cursor=seq.cursor; old_page=first;
    old_length=seq.length;
}
