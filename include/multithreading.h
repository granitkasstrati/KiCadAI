#include <functional>
#include <vector>
#include <mutex>

#include <thread_pool.h>

#ifndef MULTITHREADING_H
#define MULTITHREADING_H

template <typename T>
void mapParallel( std::function<void( T& )> toRun, std::vector<T> &over ) {
    std::mutex iter_lock;
    typename std::vector<T>::iterator iterator = over.begin();

    std::vector<std::thread> threads;

    for( unsigned int i = 0; i < 8; ++i ) 
    {
        threads.emplace_back(
            [&, end = over.end()] 
            {
                for( ;; )
                {
                    iter_lock.lock();
                    if( iterator == end ) 
                    {
                        iter_lock.unlock();
                        break;
                    }
                    T& arg = *iterator++;
                    iter_lock.unlock();

                    toRun( arg );
                }
            } );
    }
    
    for( std::thread& thread : threads )
        thread.join();
}

#endif
