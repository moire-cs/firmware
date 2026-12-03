
#pragma once

#ifdef MOIRE_GATEWAY

#include "concurrency/OSThread.h"
#include "concurrency/Lock.h"
#include <Arduino.h>

/**
 * Maximum number of sensor messages that can be held in the gateway's
 * in-memory queue while waiting for acknowledgment from the NUC server.
 *
 * If the queue reaches capacity, additional messages cannot be enqueued.
 */
#define MOIRE_MESSAGE_QUEUE_CAPACITY 20

/**
 * Interval, in milliseconds, between retransmission attempts for
 * messages that have not yet been acknowledged by the server.
 */
#define MOIRE_MESSAGE_RETRY_INTERVAL_MS 5000

/**
 * @brief Temporarily stores outgoing sensor messages until the NUC server
 * acknowledges successful receipt.
 *
 * The queue is maintained in gateway RAM so that sensor messages can be
 * retained and retransmitted when the NUC server is temporarily unavailable.
 *
 * Messages remain in the queue until a matching acknowledgment (ACK) is
 * received from the server. This allows the gateway to retry transmission
 * without immediately discarding messages when communication fails.
 *
 * Because storage is RAM-based, queued messages survive NUC server outages
 * as long as the gateway remains powered. They are not preserved across
 * gateway reboots or power loss.
 *
 * This class runs as an OSThread to periodically check for messages that
 * need to be transmitted or retransmitted.
 */
class MoireMessageQueue : private concurrency::OSThread
{
  public:
    /**
     * @brief Initializes the message queue and its background processing thread.
     */
    MoireMessageQueue();

    /**
     * @brief Adds a sensor message to the queue.
     *
     * Each message is associated with a unique event ID so that the server's
     * acknowledgment can be matched to the correct queued message.
     *
     * @param eventId Unique identifier assigned to the sensor event.
     * @param message Complete serialized sensor message to transmit.
     * @return true if the message was successfully added; false otherwise.
     */
    bool enqueue(const char *eventId, const char *message);

    /**
     * @brief Removes a message after receiving its matching server acknowledgment.
     *
     * @param eventId Identifier of the message acknowledged by the server.
     */
    void acknowledge(const char *eventId);

  protected:
    /**
     * @brief Periodically executes the queue's background processing.
     *
     * Checks for pending messages and handles their transmission or
     * retransmission.
     *
     * @return Delay, in milliseconds, before the next execution.
     */
    int32_t runOnce() override;

  private:
    /**
     * Represents one sensor message waiting for server acknowledgment.
     *
     * eventId identifies the message, while message stores its complete
     * serialized contents. lastSentAt tracks the most recent transmission
     * time, and sent indicates whether an initial transmission has occurred.
     */
    struct QueueEntry {
        char eventId[18];
        char message[256];
        uint32_t lastSentAt;
        bool sent;
    };

    // Fixed-size array of queued messages and the number of occupied entries.
    QueueEntry entries[MOIRE_MESSAGE_QUEUE_CAPACITY];
    size_t queueCount = 0;

    // Handles transmission and retransmission of messages awaiting acknowledgment.
    void sendPendingMessages();

    // Removes the queue entry associated with the specified event ID.
    void removeAcknowledged(const char *eventId);

    // Protects queue data from concurrent access by the background thread and message-handling functions.
    mutable concurrency::Lock queueLock;
};
/**
 * Shared gateway message queue instance.
 * Initialized by the gateway module during startup.
 */
extern MoireMessageQueue *moireMessageQueue;

#endif // MOIRE_GATEWAY
