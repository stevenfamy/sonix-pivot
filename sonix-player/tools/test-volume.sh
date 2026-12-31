#!/bin/sh
# What level reaches the jack: line out, Bluetooth and USB-C levels, the limit;
# a made-up mixer, no device needed.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-volume-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
mkdir "$test_dir/alsa"
cat > "$test_dir/alsa/asoundlib.h" <<'H'
#pragma once
typedef struct { int none; } snd_ctl_t;
typedef struct { const char *name; } snd_ctl_elem_id_t;
typedef struct { const char *name; long value; } snd_ctl_elem_value_t;
typedef struct { int none; } snd_ctl_elem_info_t;
typedef struct { int none; } snd_ctl_elem_list_t;
enum { SND_CTL_ELEM_IFACE_MIXER, SND_CTL_ELEM_TYPE_INTEGER };
#define snd_ctl_elem_id_alloca(p) (*(p) = &(snd_ctl_elem_id_t){0})
#define snd_ctl_elem_value_alloca(p) (*(p) = &(snd_ctl_elem_value_t){0})
#define snd_ctl_elem_info_alloca(p) (*(p) = &(snd_ctl_elem_info_t){0})
#define snd_ctl_elem_list_alloca(p) (*(p) = &(snd_ctl_elem_list_t){0})
#define snd_ctl_open(c, name, mode) (*(c) = 0, 0)
#define snd_ctl_close(c) ((void)(c), 0)
#define snd_ctl_elem_id_set_interface(i, v) ((void)(i))
#define snd_ctl_elem_id_set_name(i, n) ((i)->name = (n))
#define snd_ctl_elem_value_set_id(e, i) ((e)->name = (i)->name)
#define snd_ctl_elem_value_set_integer(e, at, v) ((e)->value = (v))
#define snd_ctl_elem_value_get_integer(e, at) ((e)->value)
#define snd_ctl_elem_write(c, e) mixer_write((e)->name, (e)->value)
#define snd_ctl_elem_read(c, e) (-1)
#define snd_ctl_elem_list(c, l) (-1)
#define snd_ctl_elem_list_get_count(l) 0
#define snd_ctl_elem_list_alloc_space(l, n) 0
#define snd_ctl_elem_list_get_id(l, i, id) ((void)(id))
#define snd_ctl_elem_list_free_space(l) ((void)(l))
#define snd_ctl_elem_info_set_id(i, id) ((void)(id))
#define snd_ctl_elem_info(c, i) (-1)
#define snd_ctl_elem_info_get_type(i) 0
#define snd_ctl_elem_info_get_name(i) ""
#define snd_ctl_elem_info_get_min(i) 0
#define snd_ctl_elem_info_get_max(i) 0
int mixer_write(const char *name, long value);
H
${CC:-cc} -std=gnu11 -g -w -fsanitize=address,undefined -I. -I"$test_dir" tests/volume-test.c -lpthread -o "$test_dir/test"
bad=0
"$test_dir/test" > "$test_dir/out" 2>/dev/null || bad=1
grep -E '^(ok|WRONG|[0-9]+ wrong)' "$test_dir/out"
exit $bad
