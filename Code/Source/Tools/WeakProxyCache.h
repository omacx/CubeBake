#pragma once
#include <memory>
#include <vector>
namespace BoxImpostor
{
    // Only live proxy handles own resources. The cache never prolongs the
    // life of an asset or renderer object across scene/engine shutdown.
    template<class Resource> class WeakProxyCache
    {
    public:
        template<class Key,class Factory> std::shared_ptr<Resource> Acquire(const Key& key,Factory create)
        {
            for(auto it=m_entries.begin();it!=m_entries.end();)
            {
                auto value=it->lock();
                if(!value){it=m_entries.erase(it);continue;}
                if(value->key==key)return value;
                ++it;
            }
            auto value=create();
            if(value)m_entries.push_back(value);
            return value;
        }
    private:
        std::vector<std::weak_ptr<Resource>> m_entries;
    };
}
