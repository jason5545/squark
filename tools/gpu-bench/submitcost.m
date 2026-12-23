/* submitcost [cbs=32] [frames=60] [heaps=0,1000,4000,16000] [kb=64] [gpu_us=100]: what a Metal 4 commit costs the CPU, by the
 * number of allocations in the queue's residency set and by how the command buffers are handed over (records 25.89).
 *
 * In the simulator IOGPUCommandQueueSubmitCommandBuffers (the kernel call Metal makes on a dispatch queue of its own)
 * took half a CPU core, single stays of 6-12 ms, and KosmicKrisp commits every command buffer by itself with one
 * residency set that holds every allocation of the device. This program has the same shape without anything else:
 * <heaps> heaps of <kb> KiB in one residency set on the queue, each frame <cbs> command buffers of one small dispatch
 * of about gpu_us, committed one by one (1x), in one commit (all), or with the set requested before every frame.
 * Output per row: process CPU ms a frame, wall ms from the first commit to the last feedback, GPU busy ms (sum of the
 * feedbacks' GPU times) and the longest gap between two command buffers on the GPU. */
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <sys/resource.h>
#include <mach/mach_time.h>
static double cpu_ms(void) { struct rusage r; getrusage(RUSAGE_SELF, &r); return (r.ru_utime.tv_sec + r.ru_stime.tv_sec) * 1e3 + (r.ru_utime.tv_usec + r.ru_stime.tv_usec) / 1e3; }
static double sys_ms(void) { struct rusage r; getrusage(RUSAGE_SELF, &r); return r.ru_stime.tv_sec * 1e3 + r.ru_stime.tv_usec / 1e3; }
static double now_ms(void) { static mach_timebase_info_data_t t; if (!t.denom) mach_timebase_info(&t); return mach_absolute_time() * (double)t.numer / t.denom / 1e6; }
static long opt(int c, char **v, const char *n, long d) { size_t l = strlen(n); for (int i = 1; i < c; i++) if (!strncmp(v[i], n, l) && v[i][l] == '=') return atol(v[i] + l + 1); return d; }
static const char *sopt(int c, char **v, const char *n, const char *d) { size_t l = strlen(n); for (int i = 1; i < c; i++) if (!strncmp(v[i], n, l) && v[i][l] == '=') return v[i] + l + 1; return d; }
static id<MTLHeap> newheap(id<MTLDevice> dev, int kb, int touch) {
  MTLHeapDescriptor *h = [MTLHeapDescriptor new]; h.size = kb * 1024; h.storageMode = MTLStorageModeShared; h.type = MTLHeapTypePlacement; h.hazardTrackingMode = MTLHazardTrackingModeUntracked;
  id<MTLHeap> x = [dev newHeapWithDescriptor:h];
  if (x && touch) { static NSMutableArray *keep; if (!keep) keep = [NSMutableArray new]; id<MTLBuffer> b = [x newBufferWithLength:kb * 1024 options:MTLResourceStorageModeShared | MTLResourceHazardTrackingModeUntracked offset:0]; memset(b.contents, 1, kb * 1024); if (keep.count < 60000) [keep addObject:b]; }
  return x;
}
int main(int argc, char **argv) { @autoreleasepool {
  int cbs = opt(argc, argv, "cbs", 32), frames = opt(argc, argv, "frames", 60), kb = opt(argc, argv, "kb", 64), churn = opt(argc, argv, "churn", 0), touch = opt(argc, argv, "touch", 0), enc = opt(argc, argv, "enc", 1), render = opt(argc, argv, "render", 0), res = opt(argc, argv, "res", 256), gus = opt(argc, argv, "gpu_us", 100);
  id<MTLDevice> dev = MTLCreateSystemDefaultDevice(); NSError *err = nil;
  id<MTL4Compiler> comp = [dev newCompilerWithDescriptor:[MTL4CompilerDescriptor new] error:&err];
  id<MTLLibrary> lib = [dev newLibraryWithSource:@"#include <metal_stdlib>\nusing namespace metal; kernel void k(device uint *b [[buffer(0)]], constant uint &n [[buffer(1)]], uint i [[thread_position_in_grid]]) { uint x = i; for (uint j = 0; j < n; j++) x = x * 1664525u + 1013904223u; b[i & 1023] = x; }" options:nil error:&err];
  if (!lib) { NSLog(@"%@", err); return 1; }
  MTL4LibraryFunctionDescriptor *fd = [MTL4LibraryFunctionDescriptor new]; fd.name = @"k"; fd.library = lib;
  MTL4ComputePipelineDescriptor *pd = [MTL4ComputePipelineDescriptor new]; pd.computeFunctionDescriptor = fd;
  id<MTLComputePipelineState> pso = [comp newComputePipelineStateWithDescriptor:pd compilerTaskOptions:nil error:&err]; if (!pso) { NSLog(@"%@", err); return 1; }
  id<MTLBuffer> buf = [dev newBufferWithLength:4096 options:MTLResourceStorageModeShared], nb = [dev newBufferWithLength:16 options:MTLResourceStorageModeShared]; *(uint32_t *)nb.contents = gus * 40;
  id<MTLTexture> rt[8]; for (int i = 0; i < 8; i++) { MTLTextureDescriptor *t = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:res height:res mipmapped:NO]; t.usage = MTLTextureUsageRenderTarget; t.storageMode = MTLStorageModePrivate; rt[i] = [dev newTextureWithDescriptor:t]; }
  char *list = strdup(sopt(argc, argv, "heaps", "0,1000,4000,16000")), *tok;
  printf("%-7s %-5s %9s %9s %9s %9s %9s\n", "heaps", "mode", "cpu/frame", "sys/frame", "wall", "gpu busy", "max gap");
  NSMutableArray *heaps = [NSMutableArray new];
  MTLResidencySetDescriptor *rd = [MTLResidencySetDescriptor new]; id<MTLResidencySet> set = [dev newResidencySetWithDescriptor:rd error:&err];
  [set addAllocation:buf]; [set addAllocation:nb]; for (int i = 0; i < 8; i++) [set addAllocation:rt[i]];
  while ((tok = strsep(&list, ","))) { int want = atoi(tok);
    while ((int)heaps.count < want) { id<MTLHeap> x = newheap(dev, kb, touch); if (!x) { printf("heap %lu failed\n", heaps.count); return 1; } [heaps addObject:x]; [set addAllocation:x]; }
    [set commit]; [set requestResidency];
    for (int mode = 0; mode < 3; mode++) {
      id<MTL4CommandQueue> q = [dev newMTL4CommandQueue]; [q addResidencySet:set];
      id<MTL4ArgumentTable> at; { MTL4ArgumentTableDescriptor *a = [MTL4ArgumentTableDescriptor new]; a.maxBufferBindCount = 2; at = [dev newArgumentTableWithDescriptor:a error:&err]; [at setAddress:buf.gpuAddress atIndex:0]; [at setAddress:nb.gpuAddress atIndex:1]; }
      double cpu = 0, sys = 0, wall = 0; __block double busy = 0, gap = 0; dispatch_semaphore_t done = dispatch_semaphore_create(0);
      NSMutableArray *al = [NSMutableArray new]; for (int i = 0; i < cbs; i++) [al addObject:[dev newCommandAllocator]];
      for (int f = 0; f < frames + 5; f++) { @autoreleasepool {
        id<MTL4CommandBuffer> cb[256]; __block double ends[256], starts[256]; __block int nf = 0; double *es = ends, *ss = starts;
        for (int i = 0; i < cbs; i++) { [al[i] reset]; cb[i] = [dev newCommandBuffer]; [cb[i] beginCommandBufferWithAllocator:al[i]]; for (int j = 0; j < enc; j++) {
          if (render) { MTL4RenderPassDescriptor *r = [MTL4RenderPassDescriptor new]; r.colorAttachments[0].texture = rt[j & 7]; r.colorAttachments[0].loadAction = render == 2 ? MTLLoadActionLoad : MTLLoadActionClear; r.colorAttachments[0].storeAction = MTLStoreActionStore;
            id<MTL4RenderCommandEncoder> e = [cb[i] renderCommandEncoderWithDescriptor:r]; [e barrierAfterQueueStages:MTLStageAll beforeStages:MTLStageVertex | MTLStageFragment visibilityOptions:MTL4VisibilityOptionDevice]; [e endEncoding]; }
          else { id<MTL4ComputeCommandEncoder> e = [cb[i] computeCommandEncoder];
            [e barrierAfterQueueStages:MTLStageDispatch beforeStages:MTLStageDispatch visibilityOptions:MTL4VisibilityOptionDevice]; [e setComputePipelineState:pso]; [e setArgumentTable:at]; [e dispatchThreads:MTLSizeMake(render < 0 ? 64 : 4096, 1, 1) threadsPerThreadgroup:MTLSizeMake(64, 1, 1)]; [e endEncoding]; } }
          [cb[i] endCommandBuffer]; }
        double c0 = cpu_ms(), s0 = sys_ms(), t0 = now_ms(); int commits = mode == 1 ? 1 : cbs, per = cbs / commits;
        if (mode == 2) [set requestResidency];
        /* churn=<n>: n allocations replaced before the frame, then commit + requestResidency, as kk_queue_submit does */
        for (int i = 0; i < churn && (int)heaps.count > i; i++) { id<MTLHeap> x = newheap(dev, kb, touch); [set removeAllocation:heaps[i]]; [set addAllocation:x]; heaps[i] = x; }
        if (churn) { [set commit]; [set requestResidency]; }
        for (int i = 0; i < commits; i++) { MTL4CommitOptions *o = [MTL4CommitOptions new]; int idx = i; [o addFeedbackHandler:^(id<MTL4CommitFeedback> fb) { ss[idx] = fb.GPUStartTime * 1e3; es[idx] = fb.GPUEndTime * 1e3; dispatch_semaphore_signal(done); }]; [q commit:&cb[i * per] count:per options:o]; }
        for (int i = 0; i < commits; i++) dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
        (void)nf; if (f >= 5) { wall += now_ms() - t0; cpu += cpu_ms() - c0; sys += sys_ms() - s0; double g = 0, b = 0; for (int i = 0; i < commits; i++) { b += es[i] - ss[i]; if (i && ss[i] - es[i - 1] > g) g = ss[i] - es[i - 1]; } busy += b; gap += g; }
      } }
      printf("%-7lu %-5s %9.3f %9.3f %9.3f %9.3f %9.3f\n", heaps.count, mode == 0 ? "1x" : mode == 1 ? "all" : "1x+rq", cpu / frames, sys / frames, wall / frames, busy / frames, gap / frames); fflush(stdout);
    } }
  return 0; } }
