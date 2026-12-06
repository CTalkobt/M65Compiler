/* ln45's base-page plan warnings (#1026): shared.c's a()..h() each keep 14 pointers across a call; p1.c calls them one at a time, p2.c as a chain (a() reaches b() ... h()). A plan made from p1, used in p2, wraps there. */
unsigned char *tab[16]; unsigned char buf[16];
unsigned char a(void); unsigned char b(void); unsigned char c(void); unsigned char d(void); unsigned char e(void); unsigned char f(void); unsigned char g(void); unsigned char h(void); 
void ha(void){ b(); } void hb(void){ c(); } void hc(void){ d(); } void hd(void){ e(); } void he(void){ f(); } void hf(void){ g(); } void hg(void){ h(); } void hh(void){} 
int main(void){ unsigned char i; for(i=0;i<16;i++) tab[i]=buf+i; return a(); }
