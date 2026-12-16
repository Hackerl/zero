#ifndef ZERO_CACHE_LRU_H
#define ZERO_CACHE_LRU_H

#include <list>
#include <optional>
#include <functional>
#include <unordered_map>

namespace zero::cache {
    template<typename K, typename V>
    class LRUCache {
    public:
        explicit LRUCache(const std::size_t capacity) : mCapacity{capacity} {
        }

        template<typename T = V>
        void set(const K &key, T &&value) {
            const auto it = mMap.find(key);

            if (it != mMap.end()) {
                if (it->second.second == mKeys.begin()) {
                    it->second.first = std::forward<T>(value);
                    return;
                }

                mKeys.erase(it->second.second);
                mKeys.push_front(key);

                it->second.first = std::forward<T>(value);
                it->second.second = mKeys.begin();

                return;
            }

            mKeys.push_front(key);
            mMap.emplace(key, std::pair{std::forward<T>(value), mKeys.begin()});

            if (size() > mCapacity) {
                mMap.erase(mKeys.back());
                mKeys.pop_back();
            }
        }

        std::optional<std::reference_wrapper<const V>> get(const K &key) {
            const auto it = mMap.find(key);

            if (it == mMap.end())
                return std::nullopt;

            if (it->second.second == mKeys.begin())
                return it->second.first;

            mKeys.erase(it->second.second);
            mKeys.push_front(key);

            it->second.second = mKeys.begin();

            return it->second.first;
        }

        [[nodiscard]] bool contains(const K &key) const {
            return mMap.contains(key);
        }

        [[nodiscard]] std::size_t size() const {
            return mMap.size();
        }

        [[nodiscard]] std::size_t capacity() const {
            return mCapacity;
        }

        [[nodiscard]] bool empty() const {
            return mMap.empty();
        }

    private:
        std::size_t mCapacity;
        std::list<K> mKeys;
        std::unordered_map<K, std::pair<V, typename std::list<K>::iterator>> mMap;
    };
}

#endif //ZERO_CACHE_LRU_H
