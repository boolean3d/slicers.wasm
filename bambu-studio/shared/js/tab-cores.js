// --js-library: the program sees min(cores, 24) processor cores, on every thread (sysconf, std::thread::hardware_concurrency,
// TBB's default concurrency all come from emscripten_num_logical_cores). One number for "cores" everywhere, as on a
// desktop. Why a cap at all: every slicing thread keeps its own allocator pages (~32 MB while slicing) and an 8 MB
// stack inside the tab's one 4 GB memory (PrusaSlicer Benchy 3.3 GB at 56 threads, 1.75 GB at 8); the page's thread
// pool is sized to match (browser-build/CMakeLists.txt PTHREAD_POOL_SIZE min(hc,24)+17).
// Why 24 and not 8 (slicer-threads-1130): at 8 the tab left most of a 20-thread laptop idle. His 12 gearbox parts laid flat
// sliced in 17.2 s at 8, 15.6 s at 12, 14.5 s at 16 and 12.7 s at 20 (desktop Bambu Studio 2.9.2, same plate, same
// machine, 20 threads: 12.2 s); the heap after the slice was 1.41 GB at 8 and 1.51 GB at 20.
// This REPLACES shared/cpp/slice-threads.cpp (tbb::global_control max_allowed_parallelism): that capped TBB's workers
// but tbb::this_task_arena::max_concurrency() still said hc, and libslic3r Thread.cpp
// name_tbb_thread_pool_threads_set_locale() (run at the first Slice) is a barrier over max_concurrency() tasks that
// each wait until all have arrived. On a computer with more cores than the cap only the capped number arrived: the
// slicing threads waited for ever and Bambu Studio froze at its first Slice (Windows Chrome, 20 hardware threads).
// One number everywhere keeps that barrier whole at any cap.
addToLibrary({
  emscripten_num_logical_cores: () => Math.min(navigator['hardwareConcurrency'] || 1, 24),
});
