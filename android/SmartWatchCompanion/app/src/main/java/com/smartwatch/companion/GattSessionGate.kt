package com.smartwatch.companion

/** Android ACKs contain no operation ID. Retire a timed-out client before accepting another write. */
internal class GattSessionGate<C : Any> {
    private data class Operation<C>(val client: C, val attribute: String, val token: Long)
    private var client: C? = null
    private var operation: Operation<C>? = null
    private var nextToken = 0L

    @Synchronized fun attach(value: C) { client = value; operation = null }
    @Synchronized fun clear() { client = null; operation = null }
    @Synchronized fun isCurrent(value: C?): Boolean = value != null && client === value
    @Synchronized fun retire(value: C) {
        if (client === value) { client = null; operation = null }
    }
    @Synchronized fun begin(value: C, attribute: String): Long? {
        if (client !== value || operation != null) return null
        return (++nextToken).also { operation = Operation(value, attribute, it) }
    }
    @Synchronized fun complete(value: C, attribute: String): Long? {
        val pending = operation ?: return null
        if (client !== value || pending.client !== value || pending.attribute != attribute) return null
        operation = null
        return pending.token
    }
    @Synchronized fun finish(token: Long) {
        if (operation?.token == token) operation = null
    }
}
