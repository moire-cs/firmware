
#include "configuration.h"

#ifdef MOIRE_GATEWAY

#include "MoireMessageQueue.h"
#include "concurrency/LockGuard.h"
#include <cstring>

/**
 * Shared instance of the gateway message queue.
 * Initialized during gateway module startup.
 */
MoireMessageQueue *moireMessageQueue = nullptr;

/**
 * @brief Constructs the message queue and initializes its background thread.
 *
 * The thread periodically checks for messages that need to be transmitted
 * or retransmitted to the NUC server.
 */
MoireMessageQueue::MoireMessageQueue() : concurrency::OSThread("MoireMessageQueue") {
    // Schedule the first queue-processing cycle.
    setIntervalFromNow(1000);
}

/**
 * @brief Adds a sensor message to the in-memory transmission queue.
 *
 * Validates the event ID and serialized message before storing them.
 * Duplicate event IDs are not added again, preventing the same event from
 * occupying multiple queue entries.
 *
 * Messages are retained until the server acknowledges the corresponding
 * event ID. If the queue reaches its configured capacity, the new message
 * is rejected.
 *
 * @param eventId Unique identifier associated with the sensor event.
 * @param message Complete serialized sensor message.
 * @return true if the message is already queued or successfully added;
 *         false if validation fails or the queue is full.
 */
bool MoireMessageQueue::enqueue(const char *eventId, const char *message)
{
    // Ensure both input strings are valid.
    if (!eventId || !message)
        return false;

    const size_t eventIdLength = strlen(eventId);
    const size_t messageLength = strlen(message);

    // Verify that both strings fit within their fixed-size storage buffers.
    if (eventIdLength == 0 || eventIdLength >= sizeof(QueueEntry::eventId) ||
        messageLength == 0 || messageLength >= sizeof(QueueEntry::message)) {
        LOG_ERROR("MoireQueue: message or event ID too large");
        return false;
    }

    // Protect queue operations from concurrent access.
    concurrency::LockGuard guard(&queueLock);

    // Prevent duplicate entries by checking whether this event is already queued.
    for (size_t i = 0; i < queueCount; i++) {
        if (strcmp(entries[i].eventId, eventId) == 0)
            return true;
    }

    // Reject new messages when the queue has reached its maximum capacity.
    if (queueCount >= MOIRE_MESSAGE_QUEUE_CAPACITY) {
        LOG_ERROR("MoireQueue: queue full; dropping event %s", eventId);
        return false;
    }

    // Store the event ID and complete serialized message in the next available entry.
    QueueEntry &entry = entries[queueCount];

    strcpy(entry.eventId, eventId);
    strcpy(entry.message, message);

    // Mark the entry as not yet transmitted so it can be sent immediately.
    entry.lastSentAt = 0;
    entry.sent = false;

    queueCount++;

    LOG_INFO("MoireQueue: queued event %s (%u/%u)",
             eventId, (unsigned)queueCount,
             (unsigned)MOIRE_MESSAGE_QUEUE_CAPACITY);

    return true;
}

/**
 * @brief Processes an acknowledgment received from the NUC server.
 *
 * The event ID identifies which queued message was successfully received
 * by the server. Only the matching message is removed from the queue.
 *
 * @param eventId Event ID included in the server acknowledgment.
 */
void MoireMessageQueue::acknowledge(const char *eventId)
{
    if (!eventId)
        return;

    // Protect the queue while locating and removing the acknowledged entry.
    concurrency::LockGuard guard(&queueLock);
    removeAcknowledged(eventId);
}

/**
 * @brief Removes the queue entry associated with an acknowledged event ID.
 *
 * Remaining entries are shifted forward to maintain a contiguous queue
 * after the acknowledged message is removed.
 *
 * @param eventId Identifier of the acknowledged message.
 */
void MoireMessageQueue::removeAcknowledged(const char *eventId)
{
    for (size_t i = 0; i < queueCount; i++) {
        if (strcmp(entries[i].eventId, eventId) == 0) {
            // Shift subsequent entries forward to fill the removed position.
            for (size_t j = i; j + 1 < queueCount; j++)
                entries[j] = entries[j + 1];

            queueCount--;

            LOG_INFO("MoireQueue: acknowledged event %s (%u remaining)",
                     eventId, (unsigned)queueCount);
            return;
        }
    }
}

/**
 * @brief Transmits one pending message when its retry interval has elapsed.
 *
 * Messages that have not been transmitted are sent immediately. Previously
 * transmitted messages are eligible for retransmission after the configured
 * retry interval if an acknowledgment has not been received.
 *
 * The message is copied while holding the queue lock, but serial transmission
 * occurs after releasing the lock to avoid blocking other queue operations.
 *
 * Only one message is transmitted per processing cycle.
 */
void MoireMessageQueue::sendPendingMessages()
{
    char message[256];
    bool messageReady = false;
    const uint32_t now = millis();

    {
        // Protect queue entries while checking transmission status and retry times.
        concurrency::LockGuard guard(&queueLock);

        for (size_t i = 0; i < queueCount; i++) {
            QueueEntry &entry = entries[i];

            // Skip messages that were sent recently and are still within the configured acknowledgment retry interval.
            if (entry.sent &&
                (uint32_t)(now - entry.lastSentAt) < MOIRE_MESSAGE_RETRY_INTERVAL_MS)
                continue;

            // Copy the message locally before releasing the queue lock.
            strcpy(message, entry.message);

            // Record the transmission attempt and its timestamp.
            entry.sent = true;
            entry.lastSentAt = now;
            messageReady = true;

            // Transmit only one message during each processing cycle.
            break;
        }
    }

    // Perform serial transmission outside the critical section.
    if (messageReady) {
        Serial.print(message);
        Serial.print("\r\n");
    }
}

/**
 * @brief Background processing routine for the message queue.
 *
 * Checks for messages that need initial transmission or retransmission,
 * then schedules the next processing cycle.
 *
 * @return Delay, in milliseconds, before the next execution.
 */
int32_t MoireMessageQueue::runOnce()
{
    sendPendingMessages();
    return 1000;
}

#endif // MOIRE_GATEWAY
