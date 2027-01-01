#include "proxy_manager.h"
#include "ikcp.h"
#include "logger.h"
#include "tcp_worker.h"
#include "thread_util.h"
#include "worker_manager.h"

ProxyManager::ProxyManager() {}

ProxyManager::~ProxyManager() {}

// log malloc
static void* my_log_ikcp_malloc(size_t size)
{
    void* ptr = malloc(size);
    LOG_LYC_INFO("my_log_ikcp_malloc "
                 << ", ptr: " << ptr << ", size: " << size);
    return ptr;
}

// log free
static void my_log_ikcp_free(void* ptr)
{
    LOG_LYC_INFO("my_log_ikcp_free "
                 << ", ptr: " << ptr);
    free(ptr);
}

int32_t ProxyManager::Init(int32_t thread_index)
{
    //{
    //    ikcp_allocator(my_log_ikcp_malloc, my_log_ikcp_free);
    //}
    AddAsyncWorkerManager(thread_index);
    Start();
    return 0;
}

int32_t ProxyManager::Init(std::vector<int32_t> thread_index_vec)
{
    for (auto& thread_index: thread_index_vec) {
        AddAsyncWorkerManager(thread_index);
    }
    return 0;
}

int32_t ProxyManager::AddAsyncWorkerManager(int32_t thread_index)
{
    int32_t err = 0;
    if (thread_index < -1) {
        err = -1;
        return err;
    }

    std::lock_guard<std::mutex> lock(m_worker_managers_mutex);
    WorkerManager*              worker_manager = new WorkerManager(this);
    err                                        = worker_manager->Init(thread_index);
    if (err) {
        return err;
    }
    worker_manager->Start();
    m_worker_managers.push(worker_manager);
    return err;
}

ProxyNode* ProxyManager::AddProxyNode(ProxyInfo* proxy_info)
{
    ProxyNode* proxy_node = nullptr;
    if (proxy_info == nullptr) {
        LOG_ERROR("ProxyManager::AddProxyNode failed, proxy_info is nullptr");
        return nullptr;
    }
    if (proxy_info->hole_socket == nullptr) {
        LOG_ERROR("ProxyManager::AddProxyNode failed, proxy_info->hole_socket is nullptr");
        return nullptr;
    }
    if (proxy_info->is_producer) {
        proxy_node = AddProxyForProducer(proxy_info);
    } else {
        proxy_node = AddProxyForConsumer(proxy_info);
    }

    return proxy_node;
}

void ProxyManager::DeleteSessionInfo(ProxyNode* proxy_node, SessionInfo* session_info)
{

    ProxyManagerUvAsyncEventInfo* async_event_info = new ProxyManagerUvAsyncEventInfo();
    async_event_info->type                         = ProxyManager::EventType::DELETE_SESSION_INFO;
    async_event_info->proxy_node                   = proxy_node;
    async_event_info->data                         = session_info;
    AddUvAsyncTask(async_event_info);
}

void ProxyManager::RemoveProxyNode(ProxyNode* proxy_node)
{
    int64_t                                               now = GetCurrentMs();
    std::unordered_map<std::string, ProxyNode*>::iterator it;
    std::string proxy_local_addr_str = proxy_node->GetProxyNodeAddr().toString();
    if (proxy_node->GetIsProducer()) {
        std::lock_guard<std::mutex> lock(m_producer_proxys_mutex[proxy_node->GetProxyType()]);
        it = m_producer_proxys[proxy_node->GetProxyType()].find(proxy_local_addr_str);
        if (it == m_producer_proxys[proxy_node->GetProxyType()].end()) {
            LOG_ERROR("ProxyManager::DeleteProxyNode it == m_producer_proxys["
                      << proxy_node->GetProxyType() << "].end() "
                      << ", proxy_local_addr_str:" << proxy_local_addr_str << ", proxy_node:" << proxy_node
                      << ", this:" << this);
            poco_assert(false);
            return;
        }
        m_producer_proxys[proxy_node->GetProxyType()].erase(it);
    } else {
        std::lock_guard<std::mutex> lock(m_consumer_proxys_mutex[proxy_node->GetProxyType()]);
        it = m_consumer_proxys[proxy_node->GetProxyType()].find(proxy_local_addr_str);
        if (it == m_consumer_proxys[proxy_node->GetProxyType()].end()) {
            LOG_ERROR("ProxyManager::DeleteProxyNode it == m_consumer_proxys["
                      << proxy_node->GetProxyType() << "].end() "
                      << ", proxy_local_addr_str:" << proxy_local_addr_str << ", proxy_node:" << proxy_node
                      << ", this:" << this);
            poco_assert(false);
            return;
        }
        m_consumer_proxys[proxy_node->GetProxyType()].erase(it);
    }

    std::lock_guard<std::mutex> lock(m_wait_delete_proxy_nodes_mutex);
    m_wait_delete_proxy_nodes.emplace(now + 1000, proxy_node);
}

WorkerManager* ProxyManager::GetNextWorkerManager()
{
    WorkerManager*              worker_manager = nullptr;
    std::lock_guard<std::mutex> lock(m_worker_managers_mutex);
    if (m_worker_managers.empty()) {
        return worker_manager;
    }
    worker_manager = m_worker_managers.front();
    m_worker_managers.pop();
    m_worker_managers.push(worker_manager);
    LOG_INFO("ProxyManager::GetNextWorkerManage "
             << ", m_worker_managers:" << worker_manager << ", thread_index:" << worker_manager->GetThreadIndex());
    return worker_manager;
}

std::string ProxyManager::GenerateSessionUid()
{
    std::string session_id(16, '0');
    uint64_t    session_id_index;
    {
        std::lock_guard<std::mutex> lock(m_next_session_id_index_mutex);
        session_id_index = m_next_session_id_index++;
    }
    std::string session_id_index_str = std::to_string(session_id_index);
    memcpy(&session_id[session_id.size() - session_id_index_str.size()], &session_id_index_str[0],
           session_id_index_str.size());

    return session_id;
}

void ProxyManager::Start()
{
    if (m_uv_loop_running) {
        return;
    }
    LOG_INFO("ProxyManager::Start this:" << this);
    m_uv_loop_running = true;
    m_thread          = std::thread(&ProxyManager::Loop, this);
    ThreadUtil::setThreadName(m_thread, "ProxyManager");
}

void ProxyManager::OnAsync(uv_async_t* handle)
{
    ProxyManagerUvAsyncEventInfo*                     async_event_info = nullptr;
    std::unordered_set<ProxyManagerUvAsyncEventInfo*> uv_async_event_set;
    SwapValidUvAsyncTask(uv_async_event_set);
    for (auto it = uv_async_event_set.begin(); it != uv_async_event_set.end(); ++it) {
        async_event_info = *it;
        // LOG_LYC_INFO("ProxyManager::OnAsyn type:"
        //              << async_event_info->type << ", " << GetEventTypeStr(async_event_info->type)
        //              << ", event_info:" << async_event_info << ", worker_manager:" << this << ", worker_name:"
        //              << async_event_info->worker->GetName() << ", worker:" << async_event_info->worker);
        if (async_event_info->proxy_node == nullptr) {
            LOG_ERROR("ProxyManager::OnAsync async_event_info->proxy_node is nullptr "
                      << ", async_event_info:" << async_event_info << ", type:" << async_event_info->type
                      << ", this:" << this);
            poco_assert(false);
            continue;
        }
        switch (async_event_info->type) {
            case ProxyManager::DELETE_SESSION_INFO: {
                async_event_info->proxy_node->OnDeleteSessionInfoAsyncEvent(&m_uv_loop, async_event_info->data);
                async_event_info->proxy_node = nullptr;
                async_event_info->data       = nullptr;
                delete async_event_info;
                async_event_info = nullptr;
                break;
            }
            default: {
                LOG_ERROR("ProxyManager::OnAsync async_event_info->type is invalid type:" << async_event_info->type);
                poco_assert(false);
                break;
            }
        }
    }
}

void ProxyManager::Loop()
{
    LOG_INFO("ProxyManager::Loop begin "
             << ", m_uv_loop_running:" << m_uv_loop_running << ", this:" << this);

    uv_loop_init(&m_uv_loop);
    m_uv_loop.data = this;
    StartTimerUv(&m_uv_loop, 1000, 1000 * 3);
    InitUvAsyncEvent(&m_uv_loop);
    LOG_INFO("ProxyManager::Loop InitUvAsyncEvent finish "
             << ", &m_uv_loop:" << &m_uv_loop << ", m_uv_loop_running:" << m_uv_loop_running << ", this:" << this);

    m_uv_loop_running = true;
    uv_run(&m_uv_loop, UV_RUN_DEFAULT);
    LOG_INFO("ProxyManager::Loop end "
             << ", this:" << this);
}

ProxyNode* ProxyManager::AddProxyForProducer(ProxyInfo* producer_proxy_info)
{
    ProxyNode*           proxy_node = nullptr;
    int32_t              err        = 0;
    Poco::Net::IPAddress ipaddr;
    if (!Poco::Net::IPAddress::tryParse(producer_proxy_info->proxy_local_ip, ipaddr)) {
        LOG_ERROR("ProxyManager::AddProxyForProducer failed proxy_local_ip invalid ip format");
        return proxy_node;
    }
    if (producer_proxy_info->proxy_local_port < 0 || producer_proxy_info->proxy_local_port > 65535) {
        LOG_ERROR("ProxyManager::AddProxyForProducer failed proxy_local_port invalid port format");
        return proxy_node;
    }
    if (!Poco::Net::IPAddress::tryParse(producer_proxy_info->remote_proxy_ip, ipaddr)) {
        LOG_ERROR("ProxyManager::AddProxyForProducer failed remote_proxy_ip invalid ip format");
        return proxy_node;
    }
    if (producer_proxy_info->remote_proxy_port < 0 || producer_proxy_info->remote_proxy_port > 65535) {
        LOG_ERROR("ProxyManager::AddProxyForProducer failed remote_proxy_port invalid port format");
        return proxy_node;
    }

    Poco::Net::SocketAddress proxy_local_addr(producer_proxy_info->proxy_local_ip,
                                              producer_proxy_info->proxy_local_port);
    std::string              proxy_local_addr_str = proxy_local_addr.toString();
    proxy_node                                    = new ProxyNode(this);
    {
        std::lock_guard<std::mutex> lock(m_producer_proxys_mutex[producer_proxy_info->proxy_type]);
        auto                        it = m_producer_proxys[producer_proxy_info->proxy_type].find(proxy_local_addr_str);
        if (it != m_producer_proxys[producer_proxy_info->proxy_type].end()) {
            LOG_ERROR("ProxyManager::AddProxyForProducer failed proxy_local_addr already exist proxy_local_addr_str:"
                      << proxy_local_addr_str);
            delete proxy_node;
            proxy_node = nullptr;
            return proxy_node;
        }
        err = proxy_node->Init(producer_proxy_info);
        if (err) {
            LOG_ERROR("ProxyManager::AddProxyForProducer failed proxy_node init fail err:" << err);
            delete proxy_node;
            proxy_node = nullptr;
            return proxy_node;
        }
        m_producer_proxys[producer_proxy_info->proxy_type].emplace(proxy_local_addr_str, proxy_node);
    }

    return proxy_node;
}

ProxyNode* ProxyManager::AddProxyForConsumer(ProxyInfo* consumer_proxy_info)
{
    ProxyNode*           proxy_node = nullptr;
    int32_t              err        = 0;
    Poco::Net::IPAddress ipaddr;
    if (!Poco::Net::IPAddress::tryParse(consumer_proxy_info->proxy_local_ip, ipaddr)) {
        LOG_ERROR("ProxyManager::AddProxyForConsumer failed proxy_local_ip invalid ip format");
        return proxy_node;
    }
    if (consumer_proxy_info->proxy_local_port < 0 || consumer_proxy_info->proxy_local_port > 65535) {
        LOG_ERROR("ProxyManager::AddProxyForConsumer failed proxy_local_port invalid port format");
        return proxy_node;
    }
    if (!Poco::Net::IPAddress::tryParse(consumer_proxy_info->remote_proxy_ip, ipaddr)) {
        LOG_ERROR("ProxyManager::AddProxyForConsumer failed remote_proxy_ip invalid ip format");
        return proxy_node;
    }
    if (consumer_proxy_info->remote_proxy_port < 0 || consumer_proxy_info->remote_proxy_port > 65535) {
        LOG_ERROR("ProxyManager::AddProxyForConsumer failed remote_proxy_port invalid port format");
        return proxy_node;
    }

    Poco::Net::SocketAddress proxy_local_addr(consumer_proxy_info->proxy_local_ip,
                                              consumer_proxy_info->proxy_local_port);
    std::string              proxy_local_addr_str = proxy_local_addr.toString();
    proxy_node                                    = new ProxyNode(this);
    {
        std::lock_guard<std::mutex> lock(m_consumer_proxys_mutex[consumer_proxy_info->proxy_type]);
        auto                        it = m_consumer_proxys[consumer_proxy_info->proxy_type].find(proxy_local_addr_str);
        if (it != m_consumer_proxys[consumer_proxy_info->proxy_type].end()) {
            LOG_ERROR("ProxyManager::AddProxyForConsumer failed proxy_local_addr already exist proxy_local_addr_str:"
                      << proxy_local_addr_str);
            delete proxy_node;
            proxy_node = nullptr;
            return proxy_node;
        }
        err = proxy_node->Init(consumer_proxy_info);
        if (err) {
            LOG_ERROR("ProxyManager::AddProxyForConsumer failed proxy_node init fail err:" << err);
            delete proxy_node;
            proxy_node = nullptr;
            return proxy_node;
        }
        m_consumer_proxys[consumer_proxy_info->proxy_type].emplace(proxy_local_addr_str, proxy_node);
    }

    return proxy_node;
}

void ProxyManager::OnTime(uv_timer_t* handle, int64_t now_time)
{
    std::lock_guard<std::mutex> lock(m_wait_delete_proxy_nodes_mutex);
    for (auto it = m_wait_delete_proxy_nodes.begin(); it != m_wait_delete_proxy_nodes.end();) {
        int64_t    remove_time = it->first;
        ProxyNode* proxy_node  = it->second;
        if (remove_time < now_time) {
            break;
        }
        std::string proxy_node_addr_str = proxy_node->GetProxyNodeAddr().toString();
        delete proxy_node;
        m_wait_delete_proxy_nodes.erase(it++);
        LOG_INFO("ProxyManager::OnTime delete "
                 << ", proxy_node:" << proxy_node << ", proxy_node_addr_str:" << proxy_node_addr_str);
    }
}
