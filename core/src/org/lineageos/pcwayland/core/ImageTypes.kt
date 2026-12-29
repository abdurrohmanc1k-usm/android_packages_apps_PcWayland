package org.lineageos.pcwayland.core

/**
 * The picture types that cross the clipboard as they are: found by their first bytes, and named by the
 * extension of the file ClipProvider serves them from.
 */
enum class ImageTypes(val mime: String, val extension: String, private val isOwn: (ByteArray) -> Boolean) {
    Png("image/png", "png", { it.startsWith(byteArrayOf(0x89.toByte(), 0x50, 0x4e, 0x47)) }),
    Jpeg("image/jpeg", "jpg", { it.startsWith(byteArrayOf(0xff.toByte(), 0xd8.toByte(), 0xff.toByte())) }),
    Gif("image/gif", "gif", { it.startsWith("GIF8".toByteArray()) }),
    Webp("image/webp", "webp", { it.startsWith("RIFF".toByteArray()) && it.sliceArray(8 until minOf(12, it.size)).contentEquals("WEBP".toByteArray()) });

    companion object {
        /** The type of a picture's [bytes], or null when it is not one of these. */
        fun of(bytes: ByteArray): ImageTypes? = entries.firstOrNull { it.isOwn(bytes) }

        fun ofExtension(extension: String): ImageTypes? = entries.firstOrNull { it.extension == extension }
    }
}

private fun ByteArray.startsWith(prefix: ByteArray) = size >= prefix.size && prefix.indices.all { this[it] == prefix[it] }
