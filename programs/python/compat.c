#include <stddef.h>
#include <string.h>
#include "../../include/altos_app_runtime.h"
void *memcpy(void *d,const void *s,size_t n){unsigned char *p=d;const unsigned char *q=s;while(n--)*p++=*q++;return d;}
void *memmove(void *d,const void *s,size_t n){unsigned char *p=d;const unsigned char *q=s;if((uintptr_t)p<=(uintptr_t)q)while(n--)*p++=*q++;else while(n){n--;p[n]=q[n];}return d;}
void *memset(void *d,int c,size_t n){unsigned char *p=d;while(n--)*p++=(unsigned char)c;return d;}
void *memchr(const void *s,int c,size_t n){const unsigned char *p=s;while(n--){if(*p==(unsigned char)c)return (void *)p;p++;}return NULL;}
int memcmp(const void *a,const void *b,size_t n){const unsigned char *p=a,*q=b;while(n--){if(*p!=*q)return (int)*p-*q;p++;q++;}return 0;}
size_t strlen(const char *s){const char *q=s;while(*q)q++;return (size_t)(q-s);}
int strcmp(const char *s,const char *t){while(*s&&*s==*t){s++;t++;}return (unsigned char)*s-(unsigned char)*t;}
int strncmp(const char *s,const char *t,size_t n){while(n--){if(!*s||*s!=*t)return (unsigned char)*s-(unsigned char)*t;s++;t++;}return 0;}
char *strchr(const char *s,int c){for(;;s++){if((unsigned char)*s==(unsigned char)c)return(char*)s;if(!*s)return NULL;}}
char *strrchr(const char *s,int c){const char *f=NULL;do{if((unsigned char)*s==(unsigned char)c)f=s;}while(*s++);return(char*)f;}
char *strstr(const char *s,const char *pat){size_t n=strlen(pat);if(!n)return(char *)s;while(*s){if(!strncmp(s,pat,n))return(char*)s;s++;}return NULL;}
char *strcpy(char *d,const char *s){char *p=d;while((*p++=*s++)){}return d;}
char *strncpy(char *d,const char *s,size_t n){size_t i=0;for(;i<n&&s[i];i++)d[i]=s[i];for(;i<n;i++)d[i]=0;return d;}
int putchar(int c){unsigned char b=(unsigned char)c;return altos_app_write(&b,1)==1?b:-1;}
