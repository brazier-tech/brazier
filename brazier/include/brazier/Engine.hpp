/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safiannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */
#pragma once

#include <boost/asio/io_context.hpp>
#include <stdexcept>

namespace brazier {

    /**
     * @brief Associates the calling thread with the io_context it is running.
     *
     * Many brazier components need access to the io_context of the thread
     * they are executing on — for example, to create timers, spawn coroutines,
     * or post work — without threading a reference through every call chain.
     * Engine provides that association on a per-thread basis.
     *
     * The intended usage is: each worker thread calls Engine::init(io) once,
     * right before io.run(), and from that point on any code running on that
     * thread can obtain the same io_context via Engine::get_io_context().
     *
     * @par Thread model
     * The binding is stored in a @c thread_local variable. Different threads
     * may be bound to different io_context instances, and the binding of one
     * thread is invisible to another. There is no locking and no shared state.
     *
     * @par Typical usage
     * @code
     * std::thread t([&io] {
     *     brazier::Engine::init(io);
     *     io.run();
     * });
     * @endcode
     *
     * @warning The class does not own the io_context. 
     *          The caller must ensure that the referenced io_context outlives every thread that been bound to it.
     */
    class Engine {
    public:
        /**
         * @brief Returns the io_context bound to the calling thread.
         * @return Reference to the io_context previously passed to init() on this thread.
         * @throws std::runtime_error if init() has not been called on the calling thread.
         *
         * The returned reference remains valid as long as the bound io_context is alive; 
         * it is not invalidated by subsequent calls to init() on other threads.
         */
        static boost::asio::io_context& get_io_context();

        /**
         * @brief Binds an io_context to the calling thread.
         * @param io_ctx io_context to associate with the calling thread.
         *
         * Overwrites any previous binding on this thread. Does not affect other threads. 
         * The io_context is not modified in any way; only a pointer to it is stored.
         *
         * @note Must be called on the thread that will run io_ctx, 
         *       before that thread starts executing code that relies on get_io_context().
         */
        static void init(boost::asio::io_context& io_ctx);

    private:
        /**
         * @brief Returns the per-thread storage slot holding the bound io_context pointer.
         * @return Reference to a thread_local pointer, initially @c nullptr.
         *
         * Implemented as a function-local @c thread_local so that the storage
         * is created on first use on each thread and destroyed when the thread exits.
         */
        static boost::asio::io_context*& io_ctx_ptr();
    };
}