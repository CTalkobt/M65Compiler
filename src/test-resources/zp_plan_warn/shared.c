/* ln45's base-page plan warnings (#1026): shared.c's a()..h() each keep 14 pointers across a call; p1.c calls them one at a time, p2.c as a chain (a() reaches b() ... h()). A plan made from p1, used in p2, wraps there. */
extern unsigned char *tab[16];
void ha(void);
void hb(void);
void hc(void);
void hd(void);
void he(void);
void hf(void);
void hg(void);
void hh(void);
unsigned char a(void) { unsigned char *q0=tab[0],*q1=tab[1],*q2=tab[2],*q3=tab[3],*q4=tab[4],*q5=tab[5],*q6=tab[6],*q7=tab[7],*q8=tab[8],*q9=tab[9],*q10=tab[10],*q11=tab[11],*q12=tab[12],*q13=tab[13]; ha(); return *q0+*q1+*q2+*q3+*q4+*q5+*q6+*q7+*q8+*q9+*q10+*q11+*q12+*q13; }
unsigned char b(void) { unsigned char *q0=tab[0],*q1=tab[1],*q2=tab[2],*q3=tab[3],*q4=tab[4],*q5=tab[5],*q6=tab[6],*q7=tab[7],*q8=tab[8],*q9=tab[9],*q10=tab[10],*q11=tab[11],*q12=tab[12],*q13=tab[13]; hb(); return *q0+*q1+*q2+*q3+*q4+*q5+*q6+*q7+*q8+*q9+*q10+*q11+*q12+*q13; }
unsigned char c(void) { unsigned char *q0=tab[0],*q1=tab[1],*q2=tab[2],*q3=tab[3],*q4=tab[4],*q5=tab[5],*q6=tab[6],*q7=tab[7],*q8=tab[8],*q9=tab[9],*q10=tab[10],*q11=tab[11],*q12=tab[12],*q13=tab[13]; hc(); return *q0+*q1+*q2+*q3+*q4+*q5+*q6+*q7+*q8+*q9+*q10+*q11+*q12+*q13; }
unsigned char d(void) { unsigned char *q0=tab[0],*q1=tab[1],*q2=tab[2],*q3=tab[3],*q4=tab[4],*q5=tab[5],*q6=tab[6],*q7=tab[7],*q8=tab[8],*q9=tab[9],*q10=tab[10],*q11=tab[11],*q12=tab[12],*q13=tab[13]; hd(); return *q0+*q1+*q2+*q3+*q4+*q5+*q6+*q7+*q8+*q9+*q10+*q11+*q12+*q13; }
unsigned char e(void) { unsigned char *q0=tab[0],*q1=tab[1],*q2=tab[2],*q3=tab[3],*q4=tab[4],*q5=tab[5],*q6=tab[6],*q7=tab[7],*q8=tab[8],*q9=tab[9],*q10=tab[10],*q11=tab[11],*q12=tab[12],*q13=tab[13]; he(); return *q0+*q1+*q2+*q3+*q4+*q5+*q6+*q7+*q8+*q9+*q10+*q11+*q12+*q13; }
unsigned char f(void) { unsigned char *q0=tab[0],*q1=tab[1],*q2=tab[2],*q3=tab[3],*q4=tab[4],*q5=tab[5],*q6=tab[6],*q7=tab[7],*q8=tab[8],*q9=tab[9],*q10=tab[10],*q11=tab[11],*q12=tab[12],*q13=tab[13]; hf(); return *q0+*q1+*q2+*q3+*q4+*q5+*q6+*q7+*q8+*q9+*q10+*q11+*q12+*q13; }
unsigned char g(void) { unsigned char *q0=tab[0],*q1=tab[1],*q2=tab[2],*q3=tab[3],*q4=tab[4],*q5=tab[5],*q6=tab[6],*q7=tab[7],*q8=tab[8],*q9=tab[9],*q10=tab[10],*q11=tab[11],*q12=tab[12],*q13=tab[13]; hg(); return *q0+*q1+*q2+*q3+*q4+*q5+*q6+*q7+*q8+*q9+*q10+*q11+*q12+*q13; }
unsigned char h(void) { unsigned char *q0=tab[0],*q1=tab[1],*q2=tab[2],*q3=tab[3],*q4=tab[4],*q5=tab[5],*q6=tab[6],*q7=tab[7],*q8=tab[8],*q9=tab[9],*q10=tab[10],*q11=tab[11],*q12=tab[12],*q13=tab[13]; hh(); return *q0+*q1+*q2+*q3+*q4+*q5+*q6+*q7+*q8+*q9+*q10+*q11+*q12+*q13; }
