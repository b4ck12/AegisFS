#include "aegis_common.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CB_EVENT_HISTORY_CAP 200u
#define CB_EVENT_DETAIL_MAX 256u
#define CB_MAX_QUEUED_EVENTS 64u
#define CB_EVENT_NODE_OFFLINE_CODE 4u

typedef struct cb_frame cb_frame_t;
typedef struct cb_subscriber cb_subscriber_t;
typedef struct cb_hub cb_hub_t;

struct cb_frame {
    uint8_t opcode;
    uint64_t request_id;
    int32_t status;
    uint32_t payload_len;
    rpc_event_push_t payload;
    cb_frame_t *next;
};

struct cb_subscriber {
    char client_id[AEGIS_MAX_HOST];
    aegis_conn_t conn;
    cb_hub_t *hub;
    pthread_mutex_t queue_mutex;
    pthread_cond_t queue_ready;
    pthread_t writer;
    bool writer_started;
    bool stop;
    bool disconnected;
    size_t queue_size;
    cb_frame_t *head;
    cb_frame_t *tail;
    cb_subscriber_t *next;
};

typedef struct {
    uint64_t id;
    uint8_t type;
    int64_t timestamp_ms;
    aegis_file_meta_t file;
    bool has_file;
    char origin[AEGIS_MAX_HOST];
    char detail[CB_EVENT_DETAIL_MAX];
} cb_event_t;

struct cb_hub {
    pthread_mutex_t mutex;
    bool shutting_down;
    cb_subscriber_t *subscribers;
    cb_event_t events[CB_EVENT_HISTORY_CAP];
    size_t event_count;
    size_t next_slot;
    uint64_t next_event_id;
};

static pthread_mutex_t cb_default_mutex = PTHREAD_MUTEX_INITIALIZER;
static cb_hub_t *cb_default_hub;

static size_t cb_length(const char *text, size_t capacity) {
    const char *end;

    if (text == NULL) return 0u;
    end = memchr(text, '\0', capacity);
    return end == NULL ? capacity : (size_t)(end - text);
}

static void cb_copy(char *dest, size_t capacity, const char *source) {
    size_t length;

    if (capacity == 0u) return;
    length = cb_length(source, capacity - 1u);
    if (length > 0u) memcpy(dest, source, length);
    dest[length] = '\0';
}

static int64_t cb_now_ms(void) {
    struct timespec now;

    if (clock_gettime(CLOCK_REALTIME, &now) != 0) {
        AEGIS_LOG_ERR("callbacks: clock_gettime failed");
        return 0;
    }
    return (int64_t)now.tv_sec * INT64_C(1000) + now.tv_nsec / 1000000L;
}

static cb_subscriber_t *cb_find(cb_hub_t *hub, const char *client_id) {
    cb_subscriber_t *item;

    for (item = hub->subscribers; item != NULL; item = item->next) {
        if (strcmp(item->client_id, client_id) == 0) return item;
    }
    return NULL;
}

static void cb_free_frames(cb_frame_t *frame) {
    while (frame != NULL) {
        cb_frame_t *next = frame->next;
        free(frame);
        frame = next;
    }
}

static cb_frame_t *cb_clear_queue_locked(cb_subscriber_t *subscriber) {
    cb_frame_t *frames = subscriber->head;

    subscriber->head = NULL;
    subscriber->tail = NULL;
    subscriber->queue_size = 0u;
    return frames;
}

static bool cb_stop_subscriber(cb_subscriber_t *subscriber) {
    cb_frame_t *queued;
    int rc;

    rc = pthread_mutex_lock(&subscriber->queue_mutex);
    if (rc != 0) {
        AEGIS_LOG_ERR("callbacks: queue lock failed during stop: %d", rc);
        return false;
    }
    subscriber->stop = true;
    queued = cb_clear_queue_locked(subscriber);
    rc = pthread_cond_signal(&subscriber->queue_ready);
    if (rc != 0) AEGIS_LOG_ERR("callbacks: queue wake failed: %d", rc);
    (void)pthread_mutex_unlock(&subscriber->queue_mutex);
    cb_free_frames(queued);

    if (subscriber->writer_started) {
        rc = pthread_join(subscriber->writer, NULL);
        if (rc != 0) {
            AEGIS_LOG_ERR("callbacks: writer join failed: %d", rc);
            return false;
        }
    }
    rc = pthread_cond_destroy(&subscriber->queue_ready);
    if (rc != 0) AEGIS_LOG_ERR("callbacks: queue condition destroy failed: %d", rc);
    rc = pthread_mutex_destroy(&subscriber->queue_mutex);
    if (rc != 0) AEGIS_LOG_ERR("callbacks: queue mutex destroy failed: %d", rc);
    free(subscriber);
    return true;
}

static void cb_mark_disconnected(cb_subscriber_t *subscriber) {
    cb_hub_t *hub = subscriber->hub;
    int rc = pthread_mutex_lock(&hub->mutex);

    if (rc != 0) {
        AEGIS_LOG_ERR("callbacks: disconnect state lock failed: %d", rc);
        return;
    }
    subscriber->disconnected = true;
    (void)pthread_mutex_unlock(&hub->mutex);
}

static void *cb_writer_main(void *arg) {
    cb_subscriber_t *subscriber = arg;

    for (;;) {
        cb_frame_t *frame;
        int rc = pthread_mutex_lock(&subscriber->queue_mutex);

        if (rc != 0) {
            AEGIS_LOG_ERR("callbacks: writer queue lock failed: %d", rc);
            cb_mark_disconnected(subscriber);
            break;
        }
        while (subscriber->head == NULL && !subscriber->stop) {
            rc = pthread_cond_wait(&subscriber->queue_ready, &subscriber->queue_mutex);
            if (rc != 0) {
                AEGIS_LOG_ERR("callbacks: writer wait failed: %d", rc);
                subscriber->stop = true;
                break;
            }
        }
        if (subscriber->stop || subscriber->head == NULL) {
            (void)pthread_mutex_unlock(&subscriber->queue_mutex);
            break;
        }
        frame = subscriber->head;
        subscriber->head = frame->next;
        if (subscriber->head == NULL) subscriber->tail = NULL;
        subscriber->queue_size--;
        (void)pthread_mutex_unlock(&subscriber->queue_mutex);

        {
            uint8_t ev_type = frame->payload.event_type;
            char ev_name[AEGIS_MAX_NAME];
            int64_t ev_ver = (int64_t)aegis_ntohll((uint64_t)frame->payload.file.version);
            uint64_t req_id = frame->request_id;
            size_t plen = frame->payload_len;
            snprintf(ev_name, sizeof(ev_name), "%s", frame->payload.file.name);

            rc = net_send_frame(&subscriber->conn, frame->opcode, frame->request_id,
                                frame->status,
                                frame->payload_len ? &frame->payload : NULL,
                                frame->payload_len);
            free(frame);
            if (rc == AEGIS_OK && plen > 0u) {
                AEGIS_LOG_INFO("RPC TX [peer=%s req=%llu] OP_EVENT_PUSH type=%u file='%s' v%lld",
                               subscriber->client_id, (unsigned long long)req_id,
                               (unsigned)ev_type, ev_name, (long long)ev_ver);
            }
        }
        if (rc != AEGIS_OK) {
            cb_mark_disconnected(subscriber);
            if (pthread_mutex_lock(&subscriber->queue_mutex) == 0) {
                cb_free_frames(cb_clear_queue_locked(subscriber));
                subscriber->stop = true;
                (void)pthread_cond_signal(&subscriber->queue_ready);
                (void)pthread_mutex_unlock(&subscriber->queue_mutex);
            }
            break;
        }
    }
    return NULL;
}

/* Called with hub->mutex held; sender threads release queue_mutex before network I/O. */
static int cb_enqueue_locked(cb_subscriber_t *subscriber, uint8_t opcode,
                             uint64_t request_id, int32_t status,
                             const rpc_event_push_t *payload) {
    cb_frame_t *frame;
    cb_frame_t *dropped = NULL;
    int rc;

    if (subscriber->disconnected) return ERR_UNAVAILABLE_OFFLINE;
    frame = calloc(1u, sizeof(*frame));
    if (frame == NULL) return ERR_DISK_IO;
    frame->opcode = opcode;
    frame->request_id = request_id;
    frame->status = status;
    if (payload != NULL) {
        frame->payload = *payload;
        frame->payload_len = (uint32_t)sizeof(frame->payload);
    }

    rc = pthread_mutex_lock(&subscriber->queue_mutex);
    if (rc != 0) {
        free(frame);
        return ERR_DISK_IO;
    }
    if (subscriber->stop || subscriber->queue_size >= CB_MAX_QUEUED_EVENTS) {
        subscriber->disconnected = true;
        subscriber->stop = true;
        dropped = cb_clear_queue_locked(subscriber);
        (void)pthread_cond_signal(&subscriber->queue_ready);
        (void)pthread_mutex_unlock(&subscriber->queue_mutex);
        free(frame);
        cb_free_frames(dropped);
        return ERR_UNAVAILABLE_OFFLINE;
    }
    if (subscriber->tail == NULL) subscriber->head = frame;
    else subscriber->tail->next = frame;
    subscriber->tail = frame;
    subscriber->queue_size++;
    rc = pthread_cond_signal(&subscriber->queue_ready);
    (void)pthread_mutex_unlock(&subscriber->queue_mutex);
    return rc == 0 ? AEGIS_OK : ERR_NET_TIMEOUT;
}

static int cb_register_internal(cb_hub_t *hub, const char *client_id,
                                aegis_conn_t *conn, bool acknowledge,
                                uint64_t request_id) {
    cb_subscriber_t *subscriber;
    cb_subscriber_t *existing;
    int rc;

    if (hub == NULL || client_id == NULL || conn == NULL || conn->fd < 0 ||
        cb_length(client_id, AEGIS_MAX_HOST) == 0u ||
        cb_length(client_id, AEGIS_MAX_HOST) >= AEGIS_MAX_HOST) {
        return ERR_INVALID_ARG;
    }
    subscriber = calloc(1u, sizeof(*subscriber));
    if (subscriber == NULL) return ERR_DISK_IO;
    cb_copy(subscriber->client_id, sizeof(subscriber->client_id), client_id);
    subscriber->conn = *conn;
    rc = pthread_mutex_init(&subscriber->queue_mutex, NULL);
    if (rc != 0) {
        free(subscriber);
        return ERR_DISK_IO;
    }
    rc = pthread_cond_init(&subscriber->queue_ready, NULL);
    if (rc != 0) {
        (void)pthread_mutex_destroy(&subscriber->queue_mutex);
        free(subscriber);
        return ERR_DISK_IO;
    }

    rc = pthread_mutex_lock(&hub->mutex);
    if (rc != 0) {
        (void)pthread_cond_destroy(&subscriber->queue_ready);
        (void)pthread_mutex_destroy(&subscriber->queue_mutex);
        free(subscriber);
        return ERR_DISK_IO;
    }
    existing = cb_find(hub, client_id);
    if (hub->shutting_down || existing != NULL) {
        bool same = !hub->shutting_down && existing != NULL &&
                    !existing->disconnected &&
                    existing->conn.fd == conn->fd && existing->conn.ssl == conn->ssl;
        if (same && acknowledge)
            rc = cb_enqueue_locked(existing, OP_WATCH_EVENTS, request_id,
                                   AEGIS_OK, NULL);
        else
            rc = same ? AEGIS_OK : ERR_UNAVAILABLE_OFFLINE;
        (void)pthread_mutex_unlock(&hub->mutex);
        (void)pthread_cond_destroy(&subscriber->queue_ready);
        (void)pthread_mutex_destroy(&subscriber->queue_mutex);
        free(subscriber);
        return rc;
    }
    subscriber->hub = hub;
    rc = pthread_create(&subscriber->writer, NULL, cb_writer_main, subscriber);
    if (rc != 0) {
        (void)pthread_mutex_unlock(&hub->mutex);
        (void)pthread_cond_destroy(&subscriber->queue_ready);
        (void)pthread_mutex_destroy(&subscriber->queue_mutex);
        free(subscriber);
        return ERR_DISK_IO;
    }
    subscriber->writer_started = true;
    subscriber->next = hub->subscribers;
    hub->subscribers = subscriber;
    if (acknowledge) {
        rc = cb_enqueue_locked(subscriber, OP_WATCH_EVENTS, request_id,
                               AEGIS_OK, NULL);
        if (rc != AEGIS_OK) hub->subscribers = subscriber->next;
    }
    if (rc != AEGIS_OK && acknowledge) {
        (void)pthread_mutex_unlock(&hub->mutex);
        (void)cb_stop_subscriber(subscriber);
        return rc;
    }
    rc = pthread_mutex_unlock(&hub->mutex);
    return rc == 0 ? AEGIS_OK : ERR_DISK_IO;
}

cb_hub_t *cb_hub_create(void) {
    cb_hub_t *hub = calloc(1u, sizeof(*hub));
    int rc;

    if (hub == NULL) return NULL;
    rc = pthread_mutex_init(&hub->mutex, NULL);
    if (rc != 0) {
        free(hub);
        return NULL;
    }
    hub->next_event_id = 1u;
    rc = pthread_mutex_lock(&cb_default_mutex);
    if (rc != 0 || cb_default_hub != NULL) {
        if (rc == 0) (void)pthread_mutex_unlock(&cb_default_mutex);
        (void)pthread_mutex_destroy(&hub->mutex);
        free(hub);
        return NULL;
    }
    cb_default_hub = hub;
    (void)pthread_mutex_unlock(&cb_default_mutex);
    return hub;
}

void cb_hub_destroy(cb_hub_t *hub) {
    cb_subscriber_t *subscribers;
    int rc;

    if (hub == NULL) return;
    rc = pthread_mutex_lock(&cb_default_mutex);
    if (rc != 0) return;
    if (cb_default_hub == hub) cb_default_hub = NULL;
    (void)pthread_mutex_unlock(&cb_default_mutex);

    rc = pthread_mutex_lock(&hub->mutex);
    if (rc != 0) return;
    hub->shutting_down = true;
    subscribers = hub->subscribers;
    hub->subscribers = NULL;
    (void)pthread_mutex_unlock(&hub->mutex);

    while (subscribers != NULL) {
        cb_subscriber_t *next = subscribers->next;
        if (!cb_stop_subscriber(subscribers)) return;
        subscribers = next;
    }
    rc = pthread_mutex_destroy(&hub->mutex);
    if (rc != 0) AEGIS_LOG_ERR("callbacks: hub mutex destroy failed: %d", rc);
    free(hub);
}

void cb_register_subscriber(cb_hub_t *hub, const char *client_id,
                            aegis_conn_t *conn) {
    int rc = cb_register_internal(hub, client_id, conn, false, 0u);

    if (rc != AEGIS_OK)
        AEGIS_LOG_WARN("callbacks: could not register subscriber (error %d)", rc);
}

void cb_unregister_subscriber(cb_hub_t *hub, const char *client_id) {
    cb_subscriber_t *subscriber;
    int rc;

    if (hub == NULL || client_id == NULL) return;
    rc = pthread_mutex_lock(&hub->mutex);
    if (rc != 0) return;
    subscriber = cb_find(hub, client_id);
    if (subscriber != NULL) {
        cb_subscriber_t **link;
        for (link = &hub->subscribers; *link != NULL; link = &(*link)->next) {
            if (*link == subscriber) {
                *link = subscriber->next;
                break;
            }
        }
    }
    (void)pthread_mutex_unlock(&hub->mutex);
    if (subscriber != NULL) (void)cb_stop_subscriber(subscriber);
}

int cb_handle_watch(cb_hub_t *hub, aegis_conn_t *conn,
                    const aegis_proto_hdr_t *request_hdr) {
    if (hub == NULL || conn == NULL || request_hdr == NULL ||
        request_hdr->msg_type != OP_WATCH_EVENTS ||
        request_hdr->payload_len != 0u || conn->peer_id[0] == '\0') {
        return ERR_INVALID_ARG;
    }
    /* The owner keeps conn open until cb_unregister_subscriber joins the writer. */
    return cb_register_internal(hub, conn->peer_id, conn, true,
                                request_hdr->request_id);
}

static void cb_normalize_file(aegis_file_meta_t *file) {
    size_t i;
    size_t count = sizeof(file->replica_nodes) / sizeof(file->replica_nodes[0]);

    file->file_id[sizeof(file->file_id) - 1u] = '\0';
    file->name[sizeof(file->name) - 1u] = '\0';
    file->sha256[sizeof(file->sha256) - 1u] = '\0';
    if (file->replica_count > count) file->replica_count = (uint8_t)count;
    for (i = 0u; i < count; i++)
        file->replica_nodes[i][sizeof(file->replica_nodes[i]) - 1u] = '\0';
}

static uint64_t cb_record_event(cb_hub_t *hub, uint8_t type,
                                const aegis_file_meta_t *file,
                                const char *origin, const char *detail) {
    cb_event_t *event = &hub->events[hub->next_slot];

    memset(event, 0, sizeof(*event));
    event->id = hub->next_event_id++;
    if (event->id == 0u) event->id = hub->next_event_id++;
    event->type = type;
    event->timestamp_ms = cb_now_ms();
    if (file != NULL) {
        event->file = *file;
        cb_normalize_file(&event->file);
        event->has_file = true;
    }
    cb_copy(event->origin, sizeof(event->origin), origin);
    cb_copy(event->detail, sizeof(event->detail), detail);
    hub->next_slot = (hub->next_slot + 1u) % CB_EVENT_HISTORY_CAP;
    if (hub->event_count < CB_EVENT_HISTORY_CAP) hub->event_count++;
    return event->id;
}

static void cb_copy_field(char *dest, size_t capacity, const char *source,
                          size_t source_capacity) {
    size_t length = cb_length(source, source_capacity);

    if (capacity == 0u) return;
    if (length >= capacity) length = capacity - 1u;
    if (length > 0u) memcpy(dest, source, length);
    dest[length] = '\0';
}

static void cb_encode_push(uint8_t type, const aegis_file_meta_t *file,
                           rpc_event_push_t *payload) {
    size_t i;

    memset(payload, 0, sizeof(*payload));
    payload->event_type = type;
    if (file == NULL) return;
    cb_copy_field(payload->file.file_id, sizeof(payload->file.file_id),
                  file->file_id, sizeof(file->file_id));
    cb_copy_field(payload->file.name, sizeof(payload->file.name),
                  file->name, sizeof(file->name));
    cb_copy_field(payload->file.sha256, sizeof(payload->file.sha256),
                  file->sha256, sizeof(file->sha256));
    payload->file.version = (int64_t)aegis_htonll((uint64_t)file->version);
    payload->file.size_bytes = (int64_t)aegis_htonll((uint64_t)file->size_bytes);
    payload->file.health = file->health;
    payload->file.replica_count = file->replica_count > 4u ? 4u : file->replica_count;
    for (i = 0u; i < 4u; i++) {
        cb_copy_field(payload->file.replica_nodes[i],
                      sizeof(payload->file.replica_nodes[i]),
                      file->replica_nodes[i], sizeof(file->replica_nodes[i]));
    }
    payload->file.updated_unix_ms =
        (int64_t)aegis_htonll((uint64_t)file->updated_unix_ms);
}

void cb_broadcast_event(cb_hub_t *hub, uint8_t event_type,
                        const aegis_file_meta_t *meta,
                        const char *origin_client_id, const char *detail) {
    rpc_event_push_t payload;
    cb_subscriber_t *item;
    uint64_t event_id;
    int rc;

    if (hub == NULL || pthread_mutex_lock(&hub->mutex) != 0) return;
    if (hub->shutting_down) {
        (void)pthread_mutex_unlock(&hub->mutex);
        return;
    }
    event_id = cb_record_event(hub, event_type, meta, origin_client_id, detail);
    cb_encode_push(event_type, meta, &payload);
    for (item = hub->subscribers; item != NULL; item = item->next) {
        if (item->disconnected ||
            (origin_client_id != NULL && origin_client_id[0] != '\0' &&
             strcmp(item->client_id, origin_client_id) == 0)) continue;
        rc = cb_enqueue_locked(item, OP_EVENT_PUSH, event_id, AEGIS_OK, &payload);
        if (rc != AEGIS_OK)
            AEGIS_LOG_WARN("callbacks: event queue failed for '%s' (%d)",
                           item->client_id, rc);
    }
    (void)pthread_mutex_unlock(&hub->mutex);
}

/* Compatibility name used by P2's current coordinator handoff. */
void cb_broadcast_file_event(cb_hub_t *hub, uint8_t event_type,
                             const aegis_file_meta_t *meta,
                             const char *origin_client_id) {
    cb_broadcast_event(hub, event_type, meta, origin_client_id, NULL);
}

static int cb_json_append(char *out, size_t capacity, size_t *length,
                          const char *format, ...) {
    va_list args;
    int written;

    if (*length >= capacity) return ERR_INVALID_ARG;
    va_start(args, format);
    written = vsnprintf(out + *length, capacity - *length, format, args);
    va_end(args);
    if (written < 0 || (size_t)written >= capacity - *length) return ERR_INVALID_ARG;
    *length += (size_t)written;
    return AEGIS_OK;
}

static int cb_json_quote(char *out, size_t capacity, size_t *length,
                         const char *text) {
    const unsigned char *p = (const unsigned char *)text;
    int rc = cb_json_append(out, capacity, length, "\"");

    if (rc != AEGIS_OK) return rc;
    for (; *p != '\0'; p++) {
        if (*p == '"' || *p == '\\')
            rc = cb_json_append(out, capacity, length, "\\%c", *p);
        else if (*p < 0x20u)
            rc = cb_json_append(out, capacity, length, "\\u%04x", (unsigned)*p);
        else
            rc = cb_json_append(out, capacity, length, "%c", *p);
        if (rc != AEGIS_OK) return rc;
    }
    return cb_json_append(out, capacity, length, "\"");
}

static const char *cb_event_name(uint8_t type) {
    switch (type) {
        case EVENT_FILE_UPDATED: return "FILE_UPDATED";
        case EVENT_FILE_CONFLICT: return "FILE_CONFLICT";
        case EVENT_REPAIR_DONE: return "REPAIR_DONE";
        case CB_EVENT_NODE_OFFLINE_CODE: return "NODE_OFFLINE";
        default: return "UNKNOWN";
    }
}

static const char *cb_health_name(uint8_t health) {
    switch (health) {
        case FILE_HEALTHY: return "HEALTHY";
        case FILE_DEGRADED: return "DEGRADED";
        case FILE_UNAVAILABLE: return "UNAVAILABLE";
        default: return "UNKNOWN";
    }
}

static int cb_json_file(char *out, size_t capacity, size_t *length,
                        const aegis_file_meta_t *file) {
    size_t i;
    size_t count = file->replica_count > 4u ? 4u : file->replica_count;
    int rc;

#define CB_WRITE(...) do { \
    rc = cb_json_append(out, capacity, length, __VA_ARGS__); \
    if (rc != AEGIS_OK) return rc; \
} while (0)
#define CB_QUOTE(value) do { \
    rc = cb_json_quote(out, capacity, length, value); \
    if (rc != AEGIS_OK) return rc; \
} while (0)
    CB_WRITE("{\"file_id\":"); CB_QUOTE(file->file_id);
    CB_WRITE(",\"name\":"); CB_QUOTE(file->name);
    CB_WRITE(",\"version\":%lld,\"sha256\":",
             (long long)file->version); CB_QUOTE(file->sha256);
    CB_WRITE(",\"size_bytes\":%lld,\"health\":",
             (long long)file->size_bytes); CB_QUOTE(cb_health_name(file->health));
    CB_WRITE(",\"replica_count\":%zu,\"replicas\":[", count);
    for (i = 0u; i < count; i++) {
        if (i > 0u) CB_WRITE(",");
        CB_QUOTE(file->replica_nodes[i]);
    }
    CB_WRITE("],\"updated_at_ms\":%lld}", (long long)file->updated_unix_ms);
#undef CB_WRITE
#undef CB_QUOTE
    return AEGIS_OK;
}

int cb_events_json_snapshot(char *out, size_t capacity, size_t *written_out) {
    cb_event_t snapshot[CB_EVENT_HISTORY_CAP];
    cb_hub_t *hub;
    size_t count = 0u;
    size_t length = 0u;
    size_t start;
    size_t i;
    int rc;

    if (out == NULL || capacity == 0u || written_out == NULL) return ERR_INVALID_ARG;
    out[0] = '\0';
    *written_out = 0u;
    rc = pthread_mutex_lock(&cb_default_mutex);
    if (rc != 0) return ERR_DB_IO;
    hub = cb_default_hub;
    if (hub != NULL && pthread_mutex_lock(&hub->mutex) != 0) {
        (void)pthread_mutex_unlock(&cb_default_mutex);
        return ERR_DB_IO;
    }
    (void)pthread_mutex_unlock(&cb_default_mutex);
    if (hub != NULL) {
        count = hub->event_count;
        start = (hub->next_slot + CB_EVENT_HISTORY_CAP - count) % CB_EVENT_HISTORY_CAP;
        for (i = 0u; i < count; i++)
            snapshot[i] = hub->events[(start + i) % CB_EVENT_HISTORY_CAP];
        (void)pthread_mutex_unlock(&hub->mutex);
    }

    rc = cb_json_append(out, capacity, &length, "[");
    if (rc != AEGIS_OK) return rc;
    for (i = 0u; i < count; i++) {
        cb_event_t *event = &snapshot[i];

        if (i > 0u) {
            rc = cb_json_append(out, capacity, &length, ",");
            if (rc != AEGIS_OK) return rc;
        }
        rc = cb_json_append(out, capacity, &length,
                            "{\"event_id\":%llu,\"event_type\":",
                            (unsigned long long)event->id);
        if (rc == AEGIS_OK) rc = cb_json_quote(out, capacity, &length,
                                               cb_event_name(event->type));
        if (rc == AEGIS_OK) rc = cb_json_append(out, capacity, &length,
                            ",\"event_type_code\":%u,\"timestamp_ms\":%lld,\"origin_client_id\":",
                            (unsigned)event->type, (long long)event->timestamp_ms);
        if (rc == AEGIS_OK) rc = cb_json_quote(out, capacity, &length, event->origin);
        if (rc == AEGIS_OK) rc = cb_json_append(out, capacity, &length, ",\"detail\":");
        if (rc == AEGIS_OK) rc = cb_json_quote(out, capacity, &length, event->detail);
        if (rc == AEGIS_OK) rc = cb_json_append(out, capacity, &length, ",\"file\":");
        if (rc == AEGIS_OK) {
            rc = event->has_file ?
                cb_json_file(out, capacity, &length, &event->file) :
                cb_json_append(out, capacity, &length, "null");
        }
        if (rc == AEGIS_OK) rc = cb_json_append(out, capacity, &length, "}");
        if (rc != AEGIS_OK) return rc;
    }
    rc = cb_json_append(out, capacity, &length, "]");
    if (rc == AEGIS_OK) *written_out = length;
    return rc;
}
