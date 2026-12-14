#!/usr/bin/env bash
set -euxo pipefail

LIBOGC_RICE_REV="${1:?missing LIBOGC_RICE_REV}"
LIBOGC2_REV="${2:?missing LIBOGC2_REV}"
LIBFAT_REV="${3:?missing LIBFAT_REV}"

mkdir -p "${DEVKITRICE}/usr/include" "${DEVKITRICE}/usr/lib/wii" "${DEVKITRICE}/usr/lib/cube" /tmp/deps

cat > "${DEVKITRICE}/rules" <<'EOF'
include $(DEVKITPPC)/base_rules
MACHDEP := -DGEKKO -mcpu=750 -meabi -msdata=sysv -mhard-float -ffunction-sections -fdata-sections
ifeq ($(PLATFORM),wii)
MACHDEP += -mrvl -DHW_RVL -Wa,-mbroadway
endif
ifeq ($(PLATFORM),cube)
MACHDEP += -mogc -DHW_DOL -Wa,-mgekko
endif
EOF

git clone https://github.com/extremscorner/libogc-rice.git /tmp/deps/libogc-rice
git -C /tmp/deps/libogc-rice checkout "${LIBOGC_RICE_REV}"
git clone https://github.com/extremscorner/libogc2.git /tmp/deps/libogc2
git -C /tmp/deps/libogc2 checkout "${LIBOGC2_REV}"

cd /tmp/deps/libogc-rice
rm -f gc/pthread.h
cp /tmp/deps/libogc2/include/malloc.h gc/malloc.h
cp -r /tmp/deps/libogc2/libc /tmp/deps/libogc-rice/libc
cp /tmp/deps/libogc2/libogc/lock_supp.c libogc/lock_supp.c
cp /tmp/deps/libogc2/libogc/sbrk.c libogc/sbrk.c

python3 - <<'PYEOF'
# Declare _memalign_r in gc/malloc.h for libogc-rice/libogc/es.c
with open("gc/malloc.h", "r") as f:
    s = f.read()
idx = s.rfind("#ifdef __cplusplus")
assert idx != -1, "closing extern C guard not found in gc/malloc.h"
s = s[:idx] + "struct _reent;\nextern void *_memalign_r(struct _reent *, size_t, size_t);\n\n" + s[idx:]
with open("gc/malloc.h", "w") as f:
    f.write(s)

# Declare mspace_strdup / mspace_strndup in libc/malloc_wii.c
with open("libc/malloc_wii.c", "r") as f:
    s = f.read()
s = s.replace(
    "#include <string.h>",
    "#include <string.h>\nchar *mspace_strdup(mspace msp, const char *str);\nchar *mspace_strndup(mspace msp, const char *str, size_t len);",
)
with open("libc/malloc_wii.c", "w") as f:
    f.write(s)

# Adapt ogc_crt0.S to devkitPPC libogc_common.ld (__app_start in .crt0, r2=_SDA2_BASE_, stack & locked-cache symbols)
with open("libogc/ogc_crt0.S", "r") as f:
    s = f.read()
s = s.replace("\t.section\t.init", '\t.section\t.crt0,"ax",@progbits')
s = s.replace(
    "\t.globl\t_start\n_start:",
    "\t.globl\t__app_start\n\t.globl\t_start\n__app_start:\n_start:",
)
s = s.replace("\tli      r2,0", "\tlis     r2,_SDA2_BASE_@h\n\tori     r2,r2,_SDA2_BASE_@l")
s += """
\t.section\t.bss,"aw",@nobits
\t.balign\t8
\t.globl\t__stack_end
__stack_end:
\t.space\t0x20000
\t.globl\t__stack_addr
__stack_addr:
\t.globl\t__intrstack_end
__intrstack_end:
\t.space\t0x4000
\t.globl\t__intrstack_addr
__intrstack_addr:

\t.globl\t__lc_bss_start
\t.globl\t__lc_bss_end
\t.set\t__lc_bss_start, 0xe0000000
\t.set\t__lc_bss_end, 0xe0004000
"""
with open("libogc/ogc_crt0.S", "w") as f:
    f.write(s)

# Replace legacy __syscalls struct hooks with devkitPPC libsysbase __SYSCALL hooks
with open("libogc/system.c", "r") as f:
    s = f.read()
old_block = """static void __init_syscall_array() {
\t__syscalls.sbrk_r = __libogc_sbrk_r;
\t__syscalls.lock_init = __libogc_lock_init;
\t__syscalls.lock_close = __libogc_lock_close;
\t__syscalls.lock_acquire = __libogc_lock_acquire;
\t__syscalls.lock_try_acquire = __libogc_lock_try_acquire;
\t__syscalls.lock_release = __libogc_lock_release;
\t__syscalls.exit = __libogc_exit;
\t__syscalls.gettod_r = __libogc_gettod_r;
\t__syscalls.clock_gettime = __libogc_clock_gettime;
\t__syscalls.clock_settime = __libogc_clock_settime;
\t__syscalls.clock_getres = __libogc_clock_getres;
\t__syscalls.nanosleep = __libogc_nanosleep;
}"""
new_block = """void __SYSCALL(exit)(int status) { __libogc_exit(status); }
int __SYSCALL(gettod_r)(struct _reent *ptr, struct timeval *tp, struct timezone *tz) { return __libogc_gettod_r(ptr, tp, tz); }
int __SYSCALL(clock_gettime)(clockid_t clock_id, struct timespec *tp) { return __libogc_clock_gettime(clock_id, tp); }
int __SYSCALL(clock_settime)(clockid_t clock_id, const struct timespec *tp) { return __libogc_clock_settime(clock_id, tp); }
int __SYSCALL(clock_getres)(clockid_t clock_id, struct timespec *res) { return __libogc_clock_getres(clock_id, res); }
int __SYSCALL(nanosleep)(const struct timespec *req, struct timespec *rem) { return __libogc_nanosleep(req, rem); }

extern void *_sbrk_r(struct _reent *ptr, ptrdiff_t incr);
static const void * const __libogc_force_refs[] __attribute__((used)) = {
\t(const void *)_sbrk_r,
\t(const void *)__syscall_exit,
\t(const void *)__syscall_gettod_r,
\t(const void *)__syscall_clock_gettime,
\t(const void *)__syscall_clock_settime,
\t(const void *)__syscall_clock_getres,
\t(const void *)__syscall_nanosleep,
\t(const void *)__syscall_lock_acquire,
\t(const void *)__syscall_lock_release,
\t(const void *)__syscall_lock_acquire_recursive,
\t(const void *)__syscall_lock_release_recursive,
\t(const void *)__syscall_malloc_lock,
\t(const void *)__syscall_malloc_unlock,
\t(const void *)__syscall_getreent,
\t(const void *)_malloc_r,
\t(const void *)_free_r,
\t(const void *)_realloc_r,
\t(const void *)_calloc_r,
};

static void __init_syscall_array(void) {
\t__asm__ volatile("" :: "r"(__libogc_force_refs));
}"""
assert old_block in s, "__init_syscall_array block not found in system.c"
s = s.replace(old_block, new_block)
with open("libogc/system.c", "w") as f:
    f.write(s)

# Build libc/ dlmalloc objects into libogc.a with gnu17
with open("Makefile", "r") as f:
    m = f.read()
m = m.replace(
    "CFLAGS\t\t:= -DLIBOGC_INTERNAL",
    "CFLAGS\t\t:= -std=gnu17 -DLIBOGC_INTERNAL -Wno-address-of-packed-member -Wno-prio-ctor-dtor",
)
m = m.replace("$(LIBWIIKEYB)", "$(LIBWIIKEYB) $(BASEDIR)/libc")
m = m.replace(
    "sbrk.o",
    "sbrk.o aligned_alloc.o malloc.o malloc_wii.o mallocr.o reallocarr.o reallocarray.o reallocf.o strdup.o strndup.o",
)
with open("Makefile", "w") as f:
    f.write(m)

# libogc2's lock_supp.c creates each newlib lock's mutex on first use. libogc-rice
# takes newlib locks (stdio, kprintf, malloc) inside SYS_Init, before its mutex
# object table exists, and LWP_MutexInit then walks an uninitialised queue: every
# program crashes before main (black screen). libogc-rice's own lock code left an
# uninitialised lock as a no-op, so do the same until multitasking is up.
with open("libogc/lock_supp.c", "r") as f:
    s = f.read()
old_mutex = """static mutex_t GetMutex(_LOCK_T *lock, bool recursive)
{
\tif (*lock == __LOCK_INITIALIZER)
\t\tLWP_MutexInit(lock, recursive);"""
new_mutex = """static bool LocksReady(void)
{
\treturn __sys_state_up(__sys_state_get());
}

static mutex_t GetMutex(_LOCK_T *lock, bool recursive)
{
\tif (*lock == __LOCK_INITIALIZER) {
\t\tif (!LocksReady())
\t\t\treturn LWP_MUTEX_NULL;
\t\tLWP_MutexInit(lock, recursive);
\t}"""
old_cond = """static cond_t GetCond(_COND_T *cond)
{
\tif (*cond == __COND_INITIALIZER)
\t\tLWP_CondInit(cond);"""
new_cond = """static cond_t GetCond(_COND_T *cond)
{
\tif (*cond == __COND_INITIALIZER) {
\t\tif (!LocksReady())
\t\t\treturn LWP_COND_NULL;
\t\tLWP_CondInit(cond);
\t}"""
old_inc = "#include <sys/lock.h>\n"
assert old_mutex in s, "GetMutex not found in lock_supp.c"
assert old_cond in s, "GetCond not found in lock_supp.c"
assert old_inc in s, "sys/lock.h include not found in lock_supp.c"
s = s.replace(old_mutex, new_mutex).replace(old_cond, new_cond)
s = s.replace(old_inc, old_inc + '#include "sys_state.h"\n', 1)
with open("libogc/lock_supp.c", "w") as f:
    f.write(s)
PYEOF

cat > libogc/newlibc.c <<'EOF'
#include <stdlib.h>
#include <string.h>
#include <sys/iosupport.h>
#include <sys/reent.h>
#include "sys_state.h"
#include "lwp_threads.h"

int libc_reentrant;
struct _reent libc_globl_reent;
static struct _reent *__current_reent = &libc_globl_reent;

extern void _reclaim_reent(struct _reent *);

struct _reent *__SYSCALL(getreent)(void)
{
	return __current_reent ? __current_reent : &libc_globl_reent;
}

int __libc_create_hook(lwp_cntrl *curr_thr, lwp_cntrl *create_thr)
{
	create_thr->libc_reent = NULL;
	return 1;
}

int __libc_start_hook(lwp_cntrl *curr_thr, lwp_cntrl *start_thr)
{
	struct _reent *ptr;

	ptr = (struct _reent*)calloc(1, sizeof(struct _reent));
	if (!ptr) abort();

	_REENT_INIT_PTR((ptr));

	start_thr->libc_reent = ptr;
	return 1;
}

int __libc_delete_hook(lwp_cntrl *curr_thr, lwp_cntrl *delete_thr)
{
	struct _reent *ptr;

	if (curr_thr == delete_thr)
		ptr = __current_reent;
	else
		ptr = (struct _reent*)delete_thr->libc_reent;

	if (ptr && ptr != &libc_globl_reent) {
		_reclaim_reent(ptr);
		free(ptr);
	}
	delete_thr->libc_reent = 0;

	if (curr_thr == delete_thr) __current_reent = &libc_globl_reent;

	return 1;
}

void __libc_init(int reentrant)
{
	libc_globl_reent = (struct _reent)_REENT_INIT((libc_globl_reent));
	__current_reent = &libc_globl_reent;

	if (reentrant) {
		__lwp_thread_setlibcreent((void**)&__current_reent);
		libc_reentrant = reentrant;
	}
}
EOF

make -j"$(nproc)" wii cube
make install-headers
cp -fr include "${DEVKITRICE}/usr/"
cp -fr lib "${DEVKITRICE}/usr/"

git clone https://github.com/extremscorner/libfat.git /tmp/deps/libfat
git -C /tmp/deps/libfat checkout "${LIBFAT_REV}"
cd /tmp/deps/libfat
make include/libfatversion.h
make -C libogc-rice PLATFORM=wii BUILD=wii_release INCLUDE="-I/tmp/deps/libfat/include -I${DEVKITRICE}/usr/include" -j"$(nproc)"
make -C libogc-rice PLATFORM=cube BUILD=cube_release INCLUDE="-I/tmp/deps/libfat/include -I${DEVKITRICE}/usr/include" -j"$(nproc)"
cp -fr include/* "${DEVKITRICE}/usr/include/"
cp -fr libogc-rice/lib/wii/libfat.a "${DEVKITRICE}/usr/lib/wii/"
cp -fr libogc-rice/lib/cube/libfat.a "${DEVKITRICE}/usr/lib/cube/"

rm -rf /tmp/deps
