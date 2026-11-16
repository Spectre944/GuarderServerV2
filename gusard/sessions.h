#pragma once
#include "gusard.h"

const uint64_t time_live = 1000 * 60 * 10;
inline  uint64_t get_time_ms()
{
    auto now = std::chrono::steady_clock::now();
    auto duration = now.time_since_epoch();
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(duration).count());
}
struct TsUserInfo
{
    uint32_t id;
    int role;
    int active;
    std::string token;
    std::string uname;
    std::string psw;
    std::string name;
    std::string phone;
    std::string mail;
    uint64_t expires_at;
};



class SessionCache
{
private:
    std::unordered_map<std::string, TsUserInfo> token_to_user_;
    std::unordered_map<std::string, std::string> username_to_token_;

    mutable std::shared_mutex mutex_;

    // Background thread control
    std::atomic<bool> running_{ true };
    std::thread cleanup_thread_;
    
    void cleanup_loop()
    {
        while (running_)
        {
            // Sleep for a configurable interval (e.g., 60 seconds)
            for (int i = 0; i < 60 && running_; ++i)
            {
                std::this_thread::sleep_for(std::chrono::seconds(1));
            }
            if (!running_)
                break;

            // Perform cleanup under exclusive lock
            std::unique_lock lock(mutex_);

            for (auto it = token_to_user_.begin(); it != token_to_user_.end(); )
            {
                if ((get_time_ms() - it->second.expires_at)>time_live)
                {
                    username_to_token_.erase(it->second.name);
                    it = token_to_user_.erase(it);
                }
                else
                {
                    ++it;
                }
            }
        }
    }

public:
    SessionCache()
    {
        cleanup_thread_ = std::thread(&SessionCache::cleanup_loop, this);
    }

    ~SessionCache()
    {
        running_ = false;
        if (cleanup_thread_.joinable())
        {
            cleanup_thread_.join();
        }
    }

    // Prevent copying
    SessionCache(const SessionCache&) = delete;
    SessionCache& operator=(const SessionCache&) = delete;

    void put(const std::string& token, TsUserInfo& user_info)
    {
        std::unique_lock lock(mutex_);

        auto it = username_to_token_.find(user_info.name);
        if (it != username_to_token_.end())
        {
            token_to_user_.erase(it->second);
            username_to_token_.erase(it);
        }

        user_info.expires_at = get_time_ms()+time_live;
        token_to_user_[token] = user_info;
        username_to_token_[user_info.name] = token;
    }
    bool put(TsUserInfo& user_info)
    {
        if (user_info.token == "")
            return false;
        std::unique_lock lock(mutex_);

        auto it = username_to_token_.find(user_info.name);
        if (it != username_to_token_.end())
        {
            token_to_user_.erase(it->second);
            username_to_token_.erase(it);
        }
        user_info.expires_at = get_time_ms()+time_live;
        token_to_user_[user_info.token] = user_info;
        username_to_token_[user_info.name] = user_info.token;
        return true;
    }
    std::optional<TsUserInfo> get_by_name(const std::string& name)
    {
        std::shared_lock lock(mutex_);
        auto it = username_to_token_.find(name);
        if (it != username_to_token_.end())//find user ->token
        {
            auto info = token_to_user_.find(it->second);
            if (info != token_to_user_.end())
            {
                info->second.expires_at = get_time_ms();
                return info->second;
            }
        }
        return std::nullopt;
    }

    std::optional<TsUserInfo> get_by_token(const std::string& token) 
    {
        std::shared_lock lock(mutex_);
        auto it = token_to_user_.find(token);
        if (it != token_to_user_.end())
        {

            it->second.expires_at = get_time_ms();
             return it->second;
        }
        return std::nullopt;
    }

    std::optional<std::string> get_token_by_username(const std::string& username) const
    {
        std::shared_lock lock(mutex_);
        auto it = username_to_token_.find(username);
        if (it != username_to_token_.end())
        {
            return it->second;
        }
        return std::nullopt;
    }

    bool remove_by_token(const std::string& token)
    {
        std::unique_lock lock(mutex_);
        auto it = token_to_user_.find(token);
        if (it != token_to_user_.end())
        {
            username_to_token_.erase(it->second.name);
            token_to_user_.erase(it);
            return true;
        }
        return false;
    }
};
extern SessionCache m_cashe;