package org.lineageos.pcwayland.core

import java.nio.ByteBuffer

/**
 * What an HTML clip carries across the JNI line: the plain text and the HTML in one byte array, a 4-byte
 * big-endian length of the plain text (UTF-8), the plain text, then the HTML. The plain text is empty when
 * the Linux app offered none. Mirrors packHtml and unpackHtml in native/core/clipboard.cc.
 */
object ClipHtml {
    class Parts(val plain: String, val html: String)

    private const val PREFIX_BYTES = 4

    fun pack(plain: String, html: String): ByteArray {
        val plainBytes = plain.toByteArray()
        val htmlBytes = html.toByteArray()
        return ByteBuffer.allocate(PREFIX_BYTES + plainBytes.size + htmlBytes.size)
            .putInt(plainBytes.size).put(plainBytes).put(htmlBytes).array()
    }

    /** The parts of [bytes], or null when it is not a packed clip. */
    fun unpack(bytes: ByteArray): Parts? {
        if (bytes.size < PREFIX_BYTES) return null
        val plainSize = ByteBuffer.wrap(bytes).int
        if (plainSize < 0 || plainSize > bytes.size - PREFIX_BYTES) return null
        val plain = bytes.decodeToString(PREFIX_BYTES, PREFIX_BYTES + plainSize)
        return Parts(plain, bytes.decodeToString(PREFIX_BYTES + plainSize, bytes.size))
    }
}
