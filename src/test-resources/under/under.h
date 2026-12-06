/* under.h — resident code under the mapped overlays' window (#944): see main.c */
unsigned int s_chain(unsigned int n);   /* safe.c: under the window */
unsigned int w_call(unsigned int x);    /* safe.c: under the window, calls the far function */
unsigned int back(unsigned int x);      /* back.c: the far function calls it (never under the window) */
__far unsigned int farf(unsigned int x);/* far.c */
