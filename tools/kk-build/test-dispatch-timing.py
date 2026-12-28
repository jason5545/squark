#!/usr/bin/env python3
"""用 CPU 模擬 Metal 回報，測試實際的取樣、回收、非同步回呼及報表。"""
import os
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile

src = Path(sys.argv[1]) if len(sys.argv) == 2 else Path.home() / "GitHub/msfs-src/kk/src"
source = (src / "src/kosmickrisp/vulkan/kk_query_pool.c").read_text()
timing = source[source.index("#define KK_TIMING_MAX"):source.index("struct kk_query_report {")]
reader = runpy.run_path(str(Path(__file__).with_name("dispatch-times.py")))
code = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <inttypes.h>
#include <string.h>
#define KK_TS_CHUNK 16u
#define KK_TS_HEAP_MAX_ENTRIES 4096u
#define DIV_ROUND_UP(n,d) (((n)+(d)-1)/(d))
#define MIN2(a,b) ((a)<(b)?(a):(b))
#define MTL_COMMAND_QUEUE_ERROR_NONE 0
#define MTL_STAGE_DISPATCH 1
typedef struct {uint64_t ticks[4096];} mtl_counter_heap;
typedef int mtl_compute_encoder;
struct mtl_feedback_data { void *user_data; uint64_t tag; int error; double gpu_start,gpu_end; };
typedef void (*mtl_feedback_handler_callback)(struct mtl_feedback_data *);
struct kk_dispatch_record { uint32_t hash,groups[3],local[3]; uint64_t indirect_addr; bool indirect; };
struct kk_device { uint64_t timing_frequency; };
struct kk_cmd_buffer {
   struct kk_timing *timing;
   struct { unsigned draws, dispatches, render_passes, compute_encoders; } record;
   struct { mtl_compute_encoder *compute; } metal;
};
static struct kk_device dev = {1000000000};
static struct kk_device *kk_cmd_buffer_device(struct kk_cmd_buffer *cmd) { return &dev; }
static mtl_counter_heap heap;
static struct { unsigned mutex,free_count; uint16_t free[16]; mtl_counter_heap *heaps[1]; } kk_ts_slots;
static void simple_mtx_lock(unsigned *m) { assert(!*m); *m=1; }
static void simple_mtx_unlock(unsigned *m) { assert(*m); *m=0; }
static bool kk_ts_take_chunk(struct kk_device *d, uint16_t *c) {
    if (!kk_ts_slots.free_count) return false;
    *c=kk_ts_slots.free[--kk_ts_slots.free_count]; return true;
}
static uint64_t next_tick=100;
static void mtl_compute_write_timestamp(mtl_compute_encoder *e, mtl_counter_heap *h, uint32_t i) {
    assert(i<4096); h->ticks[i]=next_tick; next_tick+=500;
}
static void mtl_barrier_after_encoder_stages(mtl_compute_encoder *e, unsigned a, unsigned b) { assert(a==1 && b==1); }
static void mtl_read_timestamps(mtl_counter_heap *h, unsigned i, unsigned n, uint64_t *out) {
    assert(i+n<=4096); memcpy(out,h->ticks+i,n*sizeof(*out));
}
""" + timing + r"""
static int callbacks;
static void original(struct mtl_feedback_data *d) {
    assert(d->user_data == &dev);
    assert(kk_ts_slots.free_count==16);
    callbacks++;
}
static void submit(struct kk_cmd_buffer *c, unsigned tag, bool error) {
    mtl_feedback_handler_callback cb=original;
    void *p=&dev;
    kk_timing_submit(c,&cb,&p);
    assert(c->timing==NULL);
    memset(c,0,sizeof(*c));
    struct mtl_feedback_data d={p,tag,error,1,1.001};
    cb(&d);
}
static void record(struct kk_cmd_buffer *c, unsigned n) {
    struct kk_dispatch_record r={.groups={240,150,1},.local={8,8,1}};
    c->record.draws=3;
    for (unsigned i=1;i<=n;i++) {
        c->record.dispatches=i;
        r.hash=1000+i;
        struct kk_timing *t=kk_timing_begin(c,&r);
        if (i<=128) {assert(t);kk_timing_end(t,c->metal.compute);}
        else assert(!t);
    }
}
int main(void) {
    kk_ts_slots.heaps[0]=&heap;
    for (unsigned i=0;i<16;i++) kk_ts_slots.free[kk_ts_slots.free_count++]=i;
    struct kk_cmd_buffer c={0};
    record(&c,27); assert(kk_ts_slots.free_count==12); submit(&c,1,false);
    record(&c,129); assert(kk_ts_slots.free_count==0); submit(&c,2,false);
    record(&c,1); submit(&c,3,true);
    record(&c,17); kk_timing_free(c.timing); memset(&c,0,sizeof(c));
    assert(kk_ts_slots.free_count==16);
    dev.timing_frequency=0;
    c.record.draws=3; c.record.dispatches=27; submit(&c,4,false);
    submit(&c,5,false);
    assert(callbacks==5);
}
"""


def rejects(function, *args):
    try:
        function(*args)
    except ValueError:
        return
    raise AssertionError("未攔下錯誤記錄")


with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "timing-test"
    subprocess.run([os.getenv("CC", "cc"), "-std=c11", "-Wall", "-Werror", "-fsanitize=address,undefined",
                    "-x", "c", "-", "-o", str(exe)], input=code, text=True, check=True)
    result = subprocess.run([str(exe)], stderr=subprocess.PIPE, text=True, check=True)
    log = Path(tmp) / "test.log"
    log.write_text("\n".join(reversed(result.stderr.splitlines())))
    buffers, samples = reader["read_log"](log)
    measure = reader["measurements"]
    assert sorted(buffers) == [1, 2, 3, 4]
    rows = measure(buffers[1], samples[1])
    assert len(rows) == 27 and all(row[-1] == 0.5 for row in rows)
    assert rows[0][1:4] == ("000003e9", "240x150x1", "8x8x1")
    rejects(measure, buffers[2], samples[2])
    rejects(measure, buffers[3], samples[3])
    assert measure(buffers[4], samples[4]) == []
    samples[1][7] = (*samples[1][7][:-2], 0, 0)
    rejects(measure, buffers[1], samples[1])
    log.write_text(result.stderr * 2)
    rejects(reader["read_log"], log)
    print("PASS 27 dispatches, reversed feedback, cap, reset, error, zero ticks, duplicates, CB-only")
