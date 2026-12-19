#include "formula.h"
#include <stdlib.h>
#include <string.h>

bool formula(const char *code, const struct signals *env, int *result)
{
    const char *names[]={"tick","index","random","input","music","hour","battery","page"};
    int values[]={env->tick,env->index,env->random,env->input,env->music,env->hour,env->battery,env->page};
    int stack[16], n=0;
    for(const char *s=code; *s;) {
        if (*s==' ') { s++; continue; }
        size_t length=strcspn(s," ");
        if (length>10) return false;
        char word[11]={0};
        memcpy(word,s,length);
        s+=length;
        if(length==1 && strchr("+-*/%<>",word[0])) {
            if(n<2) return false;
            int b=stack[--n], a=stack[n-1], v;
            switch(word[0]) {
            case '+': v=a+b; break;
            case '-': v=a-b; break;
            case '*': v=a*b; break;
            case '/': v=b ? a/b : 0; break;
            case '%': v=b ? a%b : 0; break;
            case '<': v=a<b; break;
            default: v=a>b; break;
            }
            stack[n-1]=v < -32767 ? -32767 : v > 32767 ? 32767 : v;
        } else {
            if(n==16) return false;
            size_t i=0;
            while(i<sizeof(values)/sizeof(*values) && strcmp(word,names[i])) i++;
            if(i<sizeof(values)/sizeof(*values)) stack[n++]=values[i];
            else {
                char *end;
                long v=strtol(word,&end,10);
                if(*end || v< -32767 || v>32767) return false;
                stack[n++]=v;
            }
        }
    }
    if(n!=1) return false;
    *result=stack[0];
    return true;
}
