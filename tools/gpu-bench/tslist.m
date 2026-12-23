/* tslist [cbs=130] [frames=60] [draw_us=20] [res=512]: what a timestamp at the start and end of a small command list costs, by how it
 * is written (records 25.89). The simulator records about 130 D3D12 command lists a frame, each with a timestamp at
 * both ends. KosmicKrisp writes one outside a render pass from a compute encoder of its own with a 1-thread dispatch.
 *   none      command buffer = one render pass
 *   encoder   compute encoder (dispatch + writeTimestampWithGranularity) before and after the render pass, as now
 *   cmdbuf    -[MTL4CommandBuffer writeTimestampIntoHeap:atIndex:] before and after it, no encoder
 *   mixed     cmdbuf before, encoder after (the end's encoder also does the result copy in KosmicKrisp)
 * Every pass starts with a queue barrier on everything before it. Per frame: process CPU, wall, GPU span (first start to
 * last end of the commits); order: how many lists' start stamps lie before the end stamp of the list before (us max). */
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <sys/resource.h>
#include <mach/mach_time.h>
static double cpu_ms(void) { struct rusage r; getrusage(RUSAGE_SELF, &r); return (r.ru_utime.tv_sec + r.ru_stime.tv_sec) * 1e3 + (r.ru_utime.tv_usec + r.ru_stime.tv_usec) / 1e3; }
static double now_ms(void) { static mach_timebase_info_data_t t; if (!t.denom) mach_timebase_info(&t); return mach_absolute_time() * (double)t.numer / t.denom / 1e6; }
static long opt(int c, char **v, const char *n, long d) { size_t l = strlen(n); for (int i = 1; i < c; i++) if (!strncmp(v[i], n, l) && v[i][l] == '=') return atol(v[i] + l + 1); return d; }
int main(int argc, char **argv) { @autoreleasepool {
  int cbs = opt(argc, argv, "cbs", 130), frames = opt(argc, argv, "frames", 60), res = opt(argc, argv, "res", 512), work = opt(argc, argv, "work", 200); NSError *err = nil;
  id<MTLDevice> dev = MTLCreateSystemDefaultDevice(); id<MTL4Compiler> comp = [dev newCompilerWithDescriptor:[MTL4CompilerDescriptor new] error:&err];
  id<MTLLibrary> lib = [dev newLibraryWithSource:@"#include <metal_stdlib>\nusing namespace metal; kernel void k(device uint *b [[buffer(0)]]) { b[0] = 0xffffffffu; } vertex float4 v(uint i [[vertex_id]]) { return float4(i == 1 ? 3 : -1, i == 2 ? 3 : -1, 0, 1); } fragment float4 f(float4 p [[position]], constant uint &n [[buffer(0)]]) { float x = p.x; for (uint i = 0; i < n; i++) x = fract(x * 1.37 + p.y); return float4(x); }" options:nil error:&err]; if (!lib) { NSLog(@"%@", err); return 1; }
  id (^fn)(NSString *) = ^id(NSString *n) { MTL4LibraryFunctionDescriptor *d = [MTL4LibraryFunctionDescriptor new]; d.name = n; d.library = lib; return d; };
  MTL4ComputePipelineDescriptor *cd = [MTL4ComputePipelineDescriptor new]; cd.computeFunctionDescriptor = fn(@"k"); id<MTLComputePipelineState> cp = [comp newComputePipelineStateWithDescriptor:cd compilerTaskOptions:nil error:&err];
  MTL4RenderPipelineDescriptor *rp = [MTL4RenderPipelineDescriptor new]; rp.vertexFunctionDescriptor = fn(@"v"); rp.fragmentFunctionDescriptor = fn(@"f"); rp.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA16Float; id<MTLRenderPipelineState> pp = [comp newRenderPipelineStateWithDescriptor:rp compilerTaskOptions:nil error:&err]; if (!cp || !pp) { NSLog(@"%@", err); return 1; }
  id<MTLBuffer> buf = [dev newBufferWithLength:4096 options:MTLResourceStorageModeShared], nb = [dev newBufferWithLength:16 options:MTLResourceStorageModeShared]; *(uint32_t *)nb.contents = work;
  MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:res height:res mipmapped:NO]; td.usage = MTLTextureUsageRenderTarget; td.storageMode = MTLStorageModePrivate; id<MTLTexture> rt = [dev newTextureWithDescriptor:td];
  id<MTLResidencySet> set = [dev newResidencySetWithDescriptor:[MTLResidencySetDescriptor new] error:&err]; [set addAllocation:buf]; [set addAllocation:nb]; [set addAllocation:rt]; [set commit]; [set requestResidency];
  MTL4CounterHeapDescriptor *hd = [MTL4CounterHeapDescriptor new]; hd.type = MTL4CounterHeapTypeTimestamp; hd.count = cbs * 2; id<MTL4CounterHeap> heap = [dev newCounterHeapWithDescriptor:hd error:&err];
  MTL4ArgumentTableDescriptor *a = [MTL4ArgumentTableDescriptor new]; a.maxBufferBindCount = 1; id<MTL4ArgumentTable> ac = [dev newArgumentTableWithDescriptor:a error:&err], af = [dev newArgumentTableWithDescriptor:a error:&err]; [ac setAddress:buf.gpuAddress atIndex:0]; [af setAddress:nb.gpuAddress atIndex:0];
  double tsus = 1e6 / [dev queryTimestampFrequency];
  printf("%-8s %9s %9s %9s %s\n", "mode", "cpu/frame", "wall", "gpu span", "order (start stamp before the previous list's end stamp)");
  const char *names[] = { "none", "encoder", "cmdbuf", "mixed" };
  for (int round = 0; round < 2; round++) for (int m = 0; m < 4; m++) {
    id<MTL4CommandQueue> q = [dev newMTL4CommandQueue]; [q addResidencySet:set]; dispatch_semaphore_t done = dispatch_semaphore_create(0); NSMutableArray *al = [NSMutableArray new]; for (int i = 0; i < cbs; i++) [al addObject:[dev newCommandAllocator]];
    double cpu = 0, wall = 0, span = 0, worst = 0; int early = 0, zero = 0, neg = 0;
    for (int f = 0; f < frames + 5; f++) @autoreleasepool { NSMutableArray *cb = [NSMutableArray new]; __block double g0 = 1e30, g1 = 0; NSLock *lk = [NSLock new];
      for (int i = 0; i < cbs; i++) { [al[i] reset]; id<MTL4CommandBuffer> c = [dev newCommandBuffer]; [c beginCommandBufferWithAllocator:al[i]];
        void (^enc)(int) = ^(int idx) { id<MTL4ComputeCommandEncoder> e = [c computeCommandEncoder]; [e barrierAfterQueueStages:MTLStageAll beforeStages:MTLStageDispatch | MTLStageBlit visibilityOptions:MTL4VisibilityOptionDevice]; [e setComputePipelineState:cp]; [e setArgumentTable:ac]; [e dispatchThreads:MTLSizeMake(1, 1, 1) threadsPerThreadgroup:MTLSizeMake(1, 1, 1)]; [e writeTimestampWithGranularity:MTL4TimestampGranularityPrecise intoHeap:heap atIndex:idx]; [e endEncoding]; };
        if (m == 1) enc(i * 2); else if (m >= 2) [c writeTimestampIntoHeap:heap atIndex:i * 2];
        MTL4RenderPassDescriptor *r = [MTL4RenderPassDescriptor new]; r.colorAttachments[0].texture = rt; r.colorAttachments[0].loadAction = MTLLoadActionLoad; r.colorAttachments[0].storeAction = MTLStoreActionStore;
        id<MTL4RenderCommandEncoder> e = [c renderCommandEncoderWithDescriptor:r]; [e barrierAfterQueueStages:MTLStageAll beforeStages:MTLStageVertex | MTLStageFragment visibilityOptions:MTL4VisibilityOptionDevice]; [e setRenderPipelineState:pp]; [e setArgumentTable:af atStages:MTLRenderStageFragment]; [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3]; [e endEncoding];
        if (m == 1 || m == 3) enc(i * 2 + 1); else if (m == 2) [c writeTimestampIntoHeap:heap atIndex:i * 2 + 1];
        [c endCommandBuffer]; [cb addObject:c]; }
      double c0 = cpu_ms(), t0 = now_ms();
      for (int i = 0; i < cbs; i++) { MTL4CommitOptions *o = [MTL4CommitOptions new]; [o addFeedbackHandler:^(id<MTL4CommitFeedback> fb) { [lk lock]; if (fb.GPUStartTime < g0) g0 = fb.GPUStartTime; if (fb.GPUEndTime > g1) g1 = fb.GPUEndTime; [lk unlock]; dispatch_semaphore_signal(done); }]; id<MTL4CommandBuffer> c = cb[i]; [q commit:&c count:1 options:o]; }
      for (int i = 0; i < cbs; i++) dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
      if (f < 5) continue; cpu += cpu_ms() - c0; wall += now_ms() - t0; span += (g1 - g0) * 1e3;
      if (m) { NSData *d = [heap resolveCounterRange:NSMakeRange(0, cbs * 2)]; const MTL4TimestampHeapEntry *t = d.bytes; for (int i = 0; i < cbs; i++) { if (!t[i * 2].timestamp || !t[i * 2 + 1].timestamp) zero++; if (t[i * 2 + 1].timestamp < t[i * 2].timestamp) neg++; if (i && t[i * 2].timestamp < t[i * 2 - 1].timestamp) { early++; double x = (t[i * 2 - 1].timestamp - t[i * 2].timestamp) * tsus; if (x > worst) worst = x; } } } }
    if (round) printf("%-8s %9.3f %9.3f %9.3f early %d of %d (max %.1f us), zero %d, end before start %d\n", names[m], cpu / frames, wall / frames, span / frames, early, frames * (cbs - 1), worst, zero, neg), fflush(stdout);
  }
  return 0; } }
