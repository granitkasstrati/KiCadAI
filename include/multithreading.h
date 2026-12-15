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
    BS::multi_future<void> futures;

    for( unsigned int i = 0; i < tp.get_thread_count(); ++i ) 
    {
        futures.push_back( tp.submit_task(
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
        ));
    }
    
    futures.wait();
}

template <typename T>
void mapParallel(std::function<void(T&)> toRun, std::vector<T> &over) {
    std::mutex iter_lock;
    typename std::vector<T>::iterator iterator = over.begin();

    thread_pool& tp = GetKiCadThreadPool();
    BS::multi_future<void> futures;

    for( unsigned int i = 0; i < tp.get_thread_count(); ++i ) 
    {
        futures.push_back( tp.submit_task(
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
        ));
    }
    
    futures.wait();
}

#endif
