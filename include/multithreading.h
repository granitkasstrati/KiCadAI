#include <functional>
#include <vector>
#include <mutex>

#include <thread_pool.h>

#ifndef MULTITHREADING_H
#define MULTITHREADING_H

template <typename T>
void mapParallelConst(std::function<void(const T&)> toRun, const std::vector<T> &over) {
    std::mutex iter_lock;
    typename std::vector<T>::const_iterator iterator = over.begin();

    thread_pool& tp = GetKiCadThreadPool();
    std::cout << tp.get_thread_count();
    // BS::multi_future<void> futures;
    std::vector<std::thread> threads;

    for( unsigned int i = 0; i < 8; ++i ) 
    {
        // futures.push_back( tp.submit_task(
        threads.emplace_back(
            [&, end = over.end()] 
            {
                for (;;) 
                {
                    iter_lock.lock();
                    if (iterator == end) {
                        iter_lock.unlock();
                        break;
                    }
                    const T& arg = *iterator;
                    ++iterator;
                    iter_lock.unlock();

                    toRun(arg);
                }
            }
        );
    }
    
    // futures.wait();
    for (auto &thread : threads) thread.join();
}

template <typename T>
void mapParallel(std::function<void(T&)> toRun, std::vector<T> &over) {
    std::mutex iter_lock;
    typename std::vector<T>::iterator iterator = over.begin();

    std::vector<std::thread> threads;
    // thread_pool& tp = GetKiCadThreadPool();
    // BS::multi_future<void> futures;

    for( unsigned int i = 0; i < 8; ++i ) 
    {
        // futures.push_back( tp.submit_task(
        threads.emplace_back(
            [&, end = over.end()] 
            {
                for (;;) 
                {
                    iter_lock.lock();
                    if (iterator == end) {
                        iter_lock.unlock();
                        break;
                    }
                    T& arg = *iterator;
                    ++iterator;
                    iter_lock.unlock();

                    toRun(arg);
                }
            }
        );
    }
    
    // futures.wait();
    for (auto &thread : threads) thread.join();
}

#endif
