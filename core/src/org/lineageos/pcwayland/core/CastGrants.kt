package org.lineageos.pcwayland.core

/**
 * A screen the person let one Linux app share again without asking (the portal's persist_mode): the app
 * ([container], [appId]), the [token] the app holds as its restore token, and the display it was
 * ([displayKey], Display.getUniqueId). A grant that is not [isPersistent] lasts until the container's session ends.
 */
data class CastGrant(
    val container: String,
    val appId: String,
    val token: String,
    val displayKey: String,
    val isPersistent: Boolean,
) {
    fun isOf(container: String, appId: String) = this.container == container && this.appId == appId
}

/** The remembered screen shares, one per app. Immutable: each change is a new list. */
class CastGrants(val all: List<CastGrant> = emptyList()) {
    /** The app's grant when [token] is the one it was given; an empty token never matches. */
    fun find(container: String, appId: String, token: String): CastGrant? =
        all.firstOrNull { token.isNotEmpty() && it.isOf(container, appId) && it.token == token }

    /** [grant] in place of the app's earlier one. An app without an id has none: its windows cannot be told apart. */
    fun with(grant: CastGrant): CastGrants =
        if (grant.appId.isEmpty() || grant.token.isEmpty()) this else CastGrants(all.filterNot { it.isOf(grant.container, grant.appId) } + grant)

    fun without(removed: Collection<CastGrant>): CastGrants = CastGrants(all - removed.toSet())

    /** The grants of [container], all of them when null. */
    fun of(container: String?): List<CastGrant> = all.filter { container == null || it.container == container }

    /** What a container's session ending forgets: the grants that were only for it. */
    fun withoutTransient(container: String): CastGrants = CastGrants(all.filterNot { it.container == container && !it.isPersistent })

    /** The text kept in the preferences: only the grants that last. */
    fun write(): String = Json.write(
        all.filter { it.isPersistent }.map {
            mapOf("container" to it.container, "app_id" to it.appId, "token" to it.token, "display" to it.displayKey)
        },
    )

    companion object {
        fun parse(text: String?): CastGrants {
            val items = text?.let(Json::parseOrNull) as? List<*> ?: return CastGrants()
            return CastGrants(items.mapNotNull(::grantOf))
        }

        private fun grantOf(item: Any?): CastGrant? {
            val fields = item as? Map<*, *> ?: return null
            val container = fields["container"] as? String
            val appId = fields["app_id"] as? String
            val token = fields["token"] as? String
            val display = fields["display"] as? String
            if (container == null || appId.isNullOrEmpty() || token.isNullOrEmpty() || display == null) return null
            return CastGrant(container, appId, token, display, isPersistent = true)
        }
    }
}
