// Fuchidory2 (copied from src/core/fd_parallel.h) - a minimal parallel-for over rows on a persistent thread pool, used by the CPU path.
// Several renders may call it at once (AE multi-frame rendering): each call runs rows itself as well, so it never waits
// on the pool to make progress, only for its helpers to leave.
#pragma once
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace fd2 {

class ThreadPool {
public:
  static ThreadPool& get() { static ThreadPool p; return p; }
  int size() const { return (int)th_.size(); }
  void push(std::function<void()> f) { { std::lock_guard<std::mutex> l(m_); q_.push_back(std::move(f)); } cv_.notify_one(); }
  ~ThreadPool() { { std::lock_guard<std::mutex> l(m_); stop_ = true; } cv_.notify_all(); for (auto& t : th_) t.join(); }
private:
  ThreadPool() {
    const int n = (int)std::max(1u, std::thread::hardware_concurrency()) - 1;
    for (int i = 0; i < n; i++) th_.emplace_back([this] { for (;;) { std::function<void()> f;
      { std::unique_lock<std::mutex> l(m_); cv_.wait(l, [this] { return stop_ || !q_.empty(); }); if (stop_ && q_.empty()) return; f = std::move(q_.front()); q_.pop_front(); }
      f(); } });
  }
  std::vector<std::thread> th_; std::mutex m_; std::condition_variable cv_; std::deque<std::function<void()>> q_; bool stop_ = false;
};

// items spread over all cores, one at a time (few, heavy items: each may take a helper of its own). f must not call
// parallelRows / parallelItems itself: a pool thread waiting for helpers queued behind it could wait for ever.
template <class F> inline void parallelItems(int items, const F& f, int minPerHelper = 1) {
  ThreadPool& pool = ThreadPool::get();
  const int helpers = std::min(pool.size(), items / std::max(1, minPerHelper) - 1);
  if (helpers <= 0) { for (int y = 0; y < items; y++) f(y); return; }
  struct State { std::atomic<int> next{ 0 }, left{ 0 }; std::mutex m; std::condition_variable cv; } st;
  st.left = helpers;
  auto run = [&st, &f, items] { for (;;) { const int y = st.next.fetch_add(1); if (y >= items) break; f(y); } };
  for (int i = 0; i < helpers; i++) pool.push([&st, run] { run(); std::lock_guard<std::mutex> l(st.m); if (st.left.fetch_sub(1) == 1) st.cv.notify_all(); });
  run();
  std::unique_lock<std::mutex> l(st.m); st.cv.wait(l, [&st] { return st.left.load() == 0; });
}

// rows of a per-pixel loop spread over all cores (every row writes only its own pixels)
template <class F> inline void parallelRows(int rows, const F& f) {
  ThreadPool& pool = ThreadPool::get();
  const int helpers = std::min(pool.size(), rows / 4);
  if (helpers <= 0) { for (int y = 0; y < rows; y++) f(y); return; }
  struct State { std::atomic<int> next{ 0 }, left{ 0 }; std::mutex m; std::condition_variable cv; } st;
  st.left = helpers;
  auto run = [&st, &f, rows] { for (;;) { const int y = st.next.fetch_add(1); if (y >= rows) break; f(y); } };
  // the count drops under the lock, so the caller cannot see 0 and return while a helper still touches st
  for (int i = 0; i < helpers; i++) pool.push([&st, run] { run(); std::lock_guard<std::mutex> l(st.m); if (st.left.fetch_sub(1) == 1) st.cv.notify_all(); });
  run();
  std::unique_lock<std::mutex> l(st.m); st.cv.wait(l, [&st] { return st.left.load() == 0; });
}

} // namespace fd2
