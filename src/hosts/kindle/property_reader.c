#define _GNU_SOURCE
#include "property_reader.h"
#include <dlfcn.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>

typedef void Lipc;

#define LOAD(name)                                  \
    do {                                            \
        *(void **)(&name) = dlsym(library, #name);  \
        if (!name) {                                \
            fprintf(stderr, "Missing %s\n", #name); \
            return 1;                               \
        }                                           \
    } while (0)

/* Answers "i|s publisher name" lines with "1 value" or "0", in order. A stuck
   publisher blocks only this process, so the caller can kill it without losing
   the power events that the bridge delivers. */
int serve_properties(void)
{
    signal(SIGPIPE, SIG_IGN);
    void *library = dlopen("liblipc.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!library) {
        fprintf(stderr, "%s\n", dlerror());
        return 1;
    }
    Lipc *(*LipcOpenNoName)(void);
    void (*LipcClose)(Lipc *);
    int (*LipcGetIntProperty)(Lipc *, const char *, const char *, int *);
    int (*LipcGetStringProperty)(Lipc *, const char *, const char *, char **);
    void (*LipcFreeString)(char *);
    LOAD(LipcOpenNoName);
    LOAD(LipcClose);
    LOAD(LipcGetIntProperty);
    LOAD(LipcGetStringProperty);
    LOAD(LipcFreeString);
    Lipc *handle = LipcOpenNoName();
    if (!handle) {
        fprintf(stderr, "Cannot open the property service\n");
        return 1;
    }
    char request[256];
    while (fgets(request, sizeof(request), stdin)) {
        char type, publisher[128], name[64];
        int number = 0;
        char *text = NULL;
        if (sscanf(request, "%c %127s %63s", &type, publisher, name) != 3)
            break;
        if (type == 'i' && LipcGetIntProperty(handle, publisher, name, &number) == 0) {
            printf("1 %d\n", number);
        } else if (type == 's' && LipcGetStringProperty(handle, publisher, name, &text) == 0
                   && text) {
            /* One reply is one line. */
            for (char *at = text; (at = strpbrk(at, "\r\n")) != NULL;)
                *at = ' ';
            printf("1 %s\n", text);
        } else {
            puts("0");
        }
        if (text)
            LipcFreeString(text);
        if (fflush(stdout) != 0)
            break;
    }
    LipcClose(handle);
    dlclose(library);
    return 0;
}
