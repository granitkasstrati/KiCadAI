/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright (C) 2026 alphaom33
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 *
 * This program is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation, either version 3 of the License, or (at your
 * option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#ifndef MULTITHREADING_H
#define MULTITHREADING_H

#include <functional>
#include <vector>
#include <mutex>
#include <thread>


/**
 * Runs aToRun over all the elements of aOver in a multithreaded manner.
 *
 * @param aToRun is the function to run.
 * @param aOver is the vector to be mapped.
 */
template <typename T>
void MapParallel( std::function<void( T& )> aToRun, std::vector<T>& aOver )
{
    std::mutex iter_lock;
    typename std::vector<T>::iterator iterator = aOver.begin();

    std::vector<std::thread> threads;

    for( unsigned int i = 0; i < std::thread::hardware_concurrency(); ++i )
    {
        threads.emplace_back(
                [&, end = aOver.end()]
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

                        aToRun( arg );
                    }
                } );
    }

    for( std::thread& thread : threads )
        thread.join();
}

#endif // MULTITHREADING_H
