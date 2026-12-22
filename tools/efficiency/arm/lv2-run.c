typedef unsigned long size_t;
typedef struct { const char *dli_fname; void *dli_fbase; const char *dli_sname; void *dli_saddr; } Dl_info;
extern int printf(const char *, ...);
extern int atoi(const char *);
extern double atof(const char *);
extern void *calloc(size_t, size_t);
extern void *dlopen(const char *, int);
extern void *dlsym(void *, const char *);
extern char *dlerror(void);
extern int dladdr(const void *, Dl_info *);
extern int fflush(void *);
extern int __libc_start_main(int (*)(int, char **), int, char **, void (*)(void), void (*)(void), void (*)(void));

typedef struct Descriptor {
    const char *uri;
    void *(*instantiate)(const struct Descriptor *, double, const char *, const void *const *);
    void (*connect_port)(void *, unsigned, void *);
    void (*activate)(void *);
    void (*run)(void *, unsigned);
    void (*deactivate)(void *);
    void (*cleanup)(void *);
    const void *(*extension_data)(const char *);
} Descriptor;

enum { kFrames = 64, kPorts = 1024 };

static int run(int argc, char **argv) {
    if (argc < 6) { printf("usage: lv2-run <so> <bundle/> <blocks> <idle|sound> <port kinds> [index=value ...]\n"); return 2; }
    void *lib = dlopen(argv[1], 2);
    if (!lib) { printf("dlopen: %s\n", dlerror()); return 1; }
    const Descriptor *(*get)(unsigned) = (const Descriptor *(*)(unsigned))dlsym(lib, "lv2_descriptor");
    const Descriptor *d = get(0);
    static const void *features[1];
    void *h = d->instantiate(d, 48000.0, argv[2], features);
    if (!h) { printf("instantiate failed\n"); return 1; }
    static float control[kPorts];
    static float audio[kPorts][kFrames];
    int n = 0;
    for (const char *k = argv[5]; *k && n < kPorts; k++, n++) {
        d->connect_port(h, (unsigned)n, *k == 'c' ? (void *)&control[n] : *k == '-' ? (void *)0 : (void *)audio[n]);
    }
    for (int a = 6; a < argc; a++) {
        const char *v = argv[a];
        while (*v && *v != '=') v++;
        control[atoi(argv[a])] = (float)atof(v + 1);
    }
    if (d->activate) d->activate(h);
    const int blocks = atoi(argv[3]), sound = argv[4][0] == 's';
    unsigned noise = 1;
    unsigned long long hash = 1469598103934665603ull;
    for (int b = 0; b < blocks; b++) {
        for (int p = 0; p < n; p++) {
            if (argv[5][p] != 'i') continue;
            for (int i = 0; i < kFrames; i++) {
                noise = noise * 1664525u + 1013904223u;
                audio[p][i] = sound ? 0.3f * (float)(int)noise / 2147483648.0f : 0.0f;
            }
        }
        d->run(h, kFrames);
        for (int p = 0; p < n; p++) {
            if (argv[5][p] != 'o') continue;
            for (int i = 0; i < kFrames; i++) {
                union { float f; unsigned u; } x = { audio[p][i] };
                hash = (hash ^ x.u) * 1099511628211ull;
            }
        }
    }
    Dl_info where;
    dladdr((void *)get, &where);
    printf("%s base %lx output %016llx\n", d->uri, (unsigned long)where.dli_fbase, hash);
    fflush((void *)0);
    return 0;
}

__attribute__((used)) void entry(long *sp) {
    __libc_start_main(run, (int)sp[0], (char **)(sp + 1), 0, 0, 0);
}

__asm__(".global _start\n_start:\n mov x29, #0\n mov x30, #0\n mov x0, sp\n and sp, x0, #-16\n b entry\n");
