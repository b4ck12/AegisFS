#include "aegis_common.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    aegis_task_fn fn;
    void         *arg;
} pool_task_t;

struct aegis_pool {
    pthread_t      *threads;
    size_t          num_workers;
    pool_task_t    *queue;
    size_t          capacity;
    size_t          head;
    size_t          tail;
    size_t          count;
    bool            stopping;
    pthread_mutex_t mu;
    pthread_cond_t  not_empty;
    pthread_cond_t  not_full;
};

static void *worker_main(void *arg) {
    aegis_pool_t *pool = (aegis_pool_t *)arg;

    for (;;) {
        pool_task_t task;

        pthread_mutex_lock(&pool->mu);
        while (pool->count == 0 && !pool->stopping) {
            pthread_cond_wait(&pool->not_empty, &pool->mu);
        }
        if (pool->count == 0 && pool->stopping) {
            pthread_mutex_unlock(&pool->mu);
            break;
        }

        task = pool->queue[pool->head];
        pool->head = (pool->head + 1u) % pool->capacity;
        pool->count--;
        pthread_cond_signal(&pool->not_full);
        pthread_mutex_unlock(&pool->mu);

        task.fn(task.arg);
    }

    return NULL;
}

aegis_pool_t *pool_create(size_t num_workers, size_t queue_capacity) {
    aegis_pool_t *pool = NULL;
    bool mu_ok = false;
    bool ne_ok = false;
    bool nf_ok = false;
    size_t created = 0;

    if (num_workers == 0 || queue_capacity == 0) {
        return NULL;
    }

    pool = (aegis_pool_t *)calloc(1, sizeof(*pool));
    if (pool == NULL) {
        goto fail;
    }

    pool->threads = (pthread_t *)calloc(num_workers, sizeof(pthread_t));
    pool->queue   = (pool_task_t *)calloc(queue_capacity, sizeof(pool_task_t));
    if (pool->threads == NULL || pool->queue == NULL) {
        goto fail;
    }

    pool->num_workers = num_workers;
    pool->capacity    = queue_capacity;

    if (pthread_mutex_init(&pool->mu, NULL) != 0) {
        goto fail;
    }
    mu_ok = true;

    if (pthread_cond_init(&pool->not_empty, NULL) != 0) {
        goto fail;
    }
    ne_ok = true;

    if (pthread_cond_init(&pool->not_full, NULL) != 0) {
        goto fail;
    }
    nf_ok = true;

    for (created = 0; created < num_workers; ++created) {
        if (pthread_create(&pool->threads[created], NULL, worker_main, pool) != 0) {
            goto fail;
        }
    }

    return pool;

fail:
    if (pool != NULL) {
        if (created > 0) {
            pthread_mutex_lock(&pool->mu);
            pool->stopping = true;
            pthread_cond_broadcast(&pool->not_empty);
            pthread_mutex_unlock(&pool->mu);
            for (size_t i = 0; i < created; ++i) {
                pthread_join(pool->threads[i], NULL);
            }
        }
        if (nf_ok) {
            pthread_cond_destroy(&pool->not_full);
        }
        if (ne_ok) {
            pthread_cond_destroy(&pool->not_empty);
        }
        if (mu_ok) {
            pthread_mutex_destroy(&pool->mu);
        }
        free(pool->threads);
        free(pool->queue);
        free(pool);
    }
    return NULL;
}

int pool_submit(aegis_pool_t *pool, aegis_task_fn fn, void *arg) {
    if (pool == NULL || fn == NULL) {
        return ERR_INVALID_ARG;
    }

    pthread_mutex_lock(&pool->mu);
    while (!pool->stopping && pool->count == pool->capacity) {
        pthread_cond_wait(&pool->not_full, &pool->mu);
    }
    if (pool->stopping) {
        pthread_mutex_unlock(&pool->mu);
        return ERR_UNAVAILABLE_OFFLINE;
    }

    pool->queue[pool->tail].fn  = fn;
    pool->queue[pool->tail].arg = arg;
    pool->tail = (pool->tail + 1u) % pool->capacity;
    pool->count++;

    pthread_cond_signal(&pool->not_empty);
    pthread_mutex_unlock(&pool->mu);
    return AEGIS_OK;
}

void pool_destroy(aegis_pool_t *pool) {
    if (pool == NULL) {
        return;
    }

    pthread_mutex_lock(&pool->mu);
    pool->stopping = true;
    pthread_cond_broadcast(&pool->not_empty);
    pthread_cond_broadcast(&pool->not_full);
    pthread_mutex_unlock(&pool->mu);

    for (size_t i = 0; i < pool->num_workers; ++i) {
        pthread_join(pool->threads[i], NULL);
    }

    pthread_cond_destroy(&pool->not_full);
    pthread_cond_destroy(&pool->not_empty);
    pthread_mutex_destroy(&pool->mu);
    free(pool->threads);
    free(pool->queue);
    free(pool);
}
