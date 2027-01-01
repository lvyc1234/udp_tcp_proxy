#include <memory>

#include "proxy_manager.h"
#include "ikcp.h"
#include "logger.h"
#include "tcp_worker.h"
#include "thread_util.h"
#include "worker_manager.h"

ProxyManager::ProxyManager() {}

ProxyManager::~ProxyManager()
{
    // Finish queued deletions before draining the maps. UDP destructors still
    // need their worker loops to close sockets and cancel outstanding sends.
    StopLoop();
    for (auto& item: m_producer_proxys[ProxyNode::UDP_UDP]) {
        delete item.second;
    }
    for (auto& item: m_consumer_proxys[ProxyNode::UDP_UDP]) {
        delete item.second;
    }
    for (auto& item: m_wait_delete_proxy_nodes) {
        delete item.second;
    }
    while (!m_worker_managers.empty()) {
        delete m_worker_managers.front();
        m_worker_managers.pop();
    }
}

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
    int32_t err = AddAsyncWorkerManager(thread_index);
    return err ? err : Start();
}

int32_t ProxyManager::Init(std::vector<int32_t> thread_index_vec)
{
    if (thread_index_vec.empty()) {
        return UV_EINVAL;
    }
    for (auto thread_index: thread_index_vec) {
        int32_t err = AddAsyncWorkerManager(thread_index);
        if (err) {
            return err;
        }
    }
    return Start();
}

int32_t ProxyManager::AddAsyncWorkerManager(int32_t thread_index)
{
    auto worker = std::make_unique<WorkerManager>(this);
    int32_t err = worker->Init(thread_index);
    if (err) {
        return err;
    }
    std::lock_guard<std::mutex> lock(m_worker_managers_mutex);
    m_worker_managers.push(worker.get());
    worker.release();
    return 0;
}

ProxyNode* ProxyManager::AddProxyNode(ProxyInfo* proxy_info)
{
    ProxyNode* proxy_node = nullptr;
    if (proxy_info == nullptr) {
        LOG_ERROR("ProxyManager::AddProxyNode failed, proxy_info is nullptr");
        return nullptr;
    }
    if (proxy_info->proxy_type < 0 || proxy_info->proxy_type >= ProxyNode::PROXYTYPE_COUNT) {
        LOG_ERROR("ProxyManager::AddProxyNode failed, invalid proxy type");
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

int32_t ProxyManager::Start()
{
    int err = StartLoop(this, 1000, 3000);
    if (!err) {
        ThreadUtil::setThreadName(m_thread, "ProxyManager");
    }
    return err;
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

ProxyNode* ProxyManager::AddProxyForProducer(ProxyInfo* producer_proxy_info)
{
    Poco::Net::IPAddress ipaddr;
    if (!Poco::Net::IPAddress::tryParse(producer_proxy_info->proxy_local_ip, ipaddr)) {
        LOG_ERROR("ProxyManager::AddProxyForProducer failed proxy_local_ip invalid ip format");
        return nullptr;
    }
    if (producer_proxy_info->proxy_local_port < 0 || producer_proxy_info->proxy_local_port > 65535) {
        LOG_ERROR("ProxyManager::AddProxyForProducer failed proxy_local_port invalid port format");
        return nullptr;
    }
    if (!Poco::Net::IPAddress::tryParse(producer_proxy_info->remote_proxy_ip, ipaddr)) {
        LOG_ERROR("ProxyManager::AddProxyForProducer failed remote_proxy_ip invalid ip format");
        return nullptr;
    }
    if (producer_proxy_info->remote_proxy_port < 0 || producer_proxy_info->remote_proxy_port > 65535) {
        LOG_ERROR("ProxyManager::AddProxyForProducer failed remote_proxy_port invalid port format");
        return nullptr;
    }

    Poco::Net::SocketAddress proxy_local_addr(producer_proxy_info->proxy_local_ip,
                                              producer_proxy_info->proxy_local_port);
    std::string              proxy_local_addr_str = proxy_local_addr.toString();
    auto                     proxy_node           = std::make_unique<ProxyNode>(this);
    {
        std::lock_guard<std::mutex> lock(m_producer_proxys_mutex[producer_proxy_info->proxy_type]);
        auto                        it = m_producer_proxys[producer_proxy_info->proxy_type].find(proxy_local_addr_str);
        if (it != m_producer_proxys[producer_proxy_info->proxy_type].end()) {
            LOG_ERROR("ProxyManager::AddProxyForProducer failed proxy_local_addr already exist proxy_local_addr_str:"
                      << proxy_local_addr_str);
            return nullptr;
        }
        int32_t err = proxy_node->Init(producer_proxy_info);
        if (err) {
            LOG_ERROR("ProxyManager::AddProxyForProducer failed proxy_node init fail err:" << err);
            return nullptr;
        }
        m_producer_proxys[producer_proxy_info->proxy_type].emplace(proxy_local_addr_str, proxy_node.get());
    }

    return proxy_node.release();
}

ProxyNode* ProxyManager::AddProxyForConsumer(ProxyInfo* consumer_proxy_info)
{
    Poco::Net::IPAddress ipaddr;
    if (!Poco::Net::IPAddress::tryParse(consumer_proxy_info->proxy_local_ip, ipaddr)) {
        LOG_ERROR("ProxyManager::AddProxyForConsumer failed proxy_local_ip invalid ip format");
        return nullptr;
    }
    if (consumer_proxy_info->proxy_local_port < 0 || consumer_proxy_info->proxy_local_port > 65535) {
        LOG_ERROR("ProxyManager::AddProxyForConsumer failed proxy_local_port invalid port format");
        return nullptr;
    }
    if (!Poco::Net::IPAddress::tryParse(consumer_proxy_info->remote_proxy_ip, ipaddr)) {
        LOG_ERROR("ProxyManager::AddProxyForConsumer failed remote_proxy_ip invalid ip format");
        return nullptr;
    }
    if (consumer_proxy_info->remote_proxy_port < 0 || consumer_proxy_info->remote_proxy_port > 65535) {
        LOG_ERROR("ProxyManager::AddProxyForConsumer failed remote_proxy_port invalid port format");
        return nullptr;
    }

    Poco::Net::SocketAddress proxy_local_addr(consumer_proxy_info->proxy_local_ip,
                                              consumer_proxy_info->proxy_local_port);
    std::string              proxy_local_addr_str = proxy_local_addr.toString();
    auto                     proxy_node           = std::make_unique<ProxyNode>(this);
    {
        std::lock_guard<std::mutex> lock(m_consumer_proxys_mutex[consumer_proxy_info->proxy_type]);
        auto                        it = m_consumer_proxys[consumer_proxy_info->proxy_type].find(proxy_local_addr_str);
        if (it != m_consumer_proxys[consumer_proxy_info->proxy_type].end()) {
            LOG_ERROR("ProxyManager::AddProxyForConsumer failed proxy_local_addr already exist proxy_local_addr_str:"
                      << proxy_local_addr_str);
            return nullptr;
        }
        int32_t err = proxy_node->Init(consumer_proxy_info);
        if (err) {
            LOG_ERROR("ProxyManager::AddProxyForConsumer failed proxy_node init fail err:" << err);
            return nullptr;
        }
        m_consumer_proxys[consumer_proxy_info->proxy_type].emplace(proxy_local_addr_str, proxy_node.get());
    }

    return proxy_node.release();
}

void ProxyManager::OnTime(uv_timer_t* handle, int64_t now_time)
{
    // A node may wait for an I/O loop during destruction. Do not hold the
    // retirement queue lock while that loop could be retiring another node.
    for (;;) {
        ProxyNode* node;
        {
            std::lock_guard<std::mutex> lock(m_wait_delete_proxy_nodes_mutex);
            auto it = m_wait_delete_proxy_nodes.begin();
            if (it == m_wait_delete_proxy_nodes.end() || it->first > now_time) {
                break;
            }
            node = it->second;
            m_wait_delete_proxy_nodes.erase(it);
        }
        delete node;
    }
}
