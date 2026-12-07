#include "queue.hpp"

namespace Soundux::Objects
{
    void Queue::handle()
    {
        std::unique_lock lock(queueMutex);
        while (!stop)
        {
            cv.wait(lock, [&]() { return !queue.empty() || stop; });
            while (!stop && !queue.empty())
            {
                auto it = queue.begin();
                auto fn = std::move(it->second);
                queue.erase(it);

                lock.unlock();
                try
                {
                    if (fn)
                    {
                        fn();
                    }
                }
                catch (...)
                {
                }
                lock.lock();
            }
        }
    }

    void Queue::push_unique(std::uint64_t id, std::function<void()> function)
    {
        std::unique_lock lock(queueMutex);
        if (stop || queue.find(id) != queue.end())
        {
            return;
        }

        queue.emplace(id, std::move(function));
        lock.unlock();

        cv.notify_one();
    }

    void Queue::shutdown()
    {
        {
            std::lock_guard lock(queueMutex);
            stop = true;
            queue.clear();
        }
        cv.notify_all();
        if (handler.joinable())
        {
            handler.join();
        }
    }

    Queue::Queue()
    {
        handler = std::thread([this] { handle(); });
    }
    Queue::~Queue()
    {
        shutdown();
    }
} // namespace Soundux::Objects