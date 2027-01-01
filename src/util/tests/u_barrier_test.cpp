/*
 * Copyright 2026 LiberNT
 * SPDX-License-Identifier: MIT
 */

#include <atomic>
#include <thread>
#include <vector>
#include <gtest/gtest.h>
#include "util/u_queue.h"
#include "util/u_thread.h"

/* Like PTHREAD_BARRIER_SERIAL_THREAD: callers clean up in the thread that gets true */
TEST(UtilBarrier, OneThreadIsTold)
{
   const unsigned count = 4;
   util_barrier barrier;

   util_barrier_init(&barrier, count);
   for (unsigned round = 0; round < 100; round++) {
      std::atomic<unsigned> told(0);
      std::vector<std::thread> threads;

      for (unsigned i = 0; i < count; i++)
         threads.emplace_back([&] { told += util_barrier_wait(&barrier); });
      for (auto &thread : threads)
         thread.join();
      ASSERT_EQ(told, 1u);
   }
   util_barrier_destroy(&barrier);
}

static void
count_job(void *data, void *gdata, int thread_index)
{
   ++*static_cast<std::atomic<unsigned> *>(data);
}

TEST(UtilQueue, FinishWithSeveralThreads)
{
   std::atomic<unsigned> done(0);
   struct util_queue queue;

   ASSERT_TRUE(util_queue_init(&queue, "test", 8, 4, 0, NULL));
   for (unsigned round = 1; round <= 2000; round++) {
      util_queue_add_job(&queue, &done, NULL, count_job, NULL, 0);
      util_queue_finish(&queue);
      ASSERT_EQ(done, round);
   }
   util_queue_destroy(&queue);
}
