package com.sertay.translatenxbridge

import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonElement
import kotlinx.serialization.json.JsonNull
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.booleanOrNull
import kotlinx.serialization.json.doubleOrNull
import kotlinx.serialization.json.longOrNull

// Android'deki org.json'un kullanılan kısmı: taşınan kod aynı kalsın

private fun toElement(v: Any?): JsonElement = when (v) {
    null -> JsonNull
    is JSONObject -> JsonObject(v.map.mapValues { toElement(it.value) })
    is JSONArray -> JsonArray(v.list.map(::toElement))
    is Map<*, *> -> JsonObject(v.entries.associate { it.key.toString() to toElement(it.value) })
    is Collection<*> -> JsonArray(v.map(::toElement))
    is Boolean -> JsonPrimitive(v)
    is Number -> JsonPrimitive(v)
    else -> JsonPrimitive(v.toString())
}

private fun fromElement(e: JsonElement): Any? = when (e) {
    is JsonNull -> null
    is JsonObject -> JSONObject(e.mapValuesTo(LinkedHashMap()) { fromElement(it.value) }, Unit)
    is JsonArray -> JSONArray(e.mapTo(ArrayList(), ::fromElement), Unit)
    is JsonPrimitive -> if (e.isString) e.content else e.booleanOrNull ?: e.longOrNull ?: e.doubleOrNull ?: e.content
}

internal fun parseJson(text: String): Any? = fromElement(Json.parseToJsonElement(text))

class JSONObject internal constructor(internal val map: LinkedHashMap<String, Any?>, @Suppress("UNUSED_PARAMETER") mark: Unit) {
    constructor() : this(LinkedHashMap(), Unit)
    constructor(text: String) : this((parseJson(text) as? JSONObject ?: throw IllegalArgumentException("JSON")).map, Unit)
    constructor(values: Map<*, *>) : this(LinkedHashMap(values.entries.associate { it.key.toString() to it.value }), Unit)

    fun put(key: String, value: Any?): JSONObject = apply { if (value == null) map.remove(key) else map[key] = value }
    fun has(key: String) = key in map
    fun length() = map.size
    fun keys(): Iterator<String> = map.keys.toList().iterator()
    fun opt(key: String): Any? = map[key]
    fun optJSONObject(key: String) = map[key] as? JSONObject
    fun optJSONArray(key: String) = map[key] as? JSONArray
    fun optString(key: String, fallback: String = ""): String = map[key]?.toString() ?: fallback
    fun optBoolean(key: String, fallback: Boolean = false) = map[key] as? Boolean ?: fallback
    fun optDouble(key: String, fallback: Double = Double.NaN) = (map[key] as? Number)?.toDouble() ?: fallback
    fun getString(key: String): String = map.getValue(key).toString()
    fun getLong(key: String): Long = (map.getValue(key) as Number).toLong()
    fun getJSONObject(key: String) = map.getValue(key) as JSONObject
    fun getJSONArray(key: String) = map.getValue(key) as JSONArray
    override fun toString() = toElement(this).toString()
}

class JSONArray internal constructor(internal val list: ArrayList<Any?>, @Suppress("UNUSED_PARAMETER") mark: Unit) {
    constructor() : this(ArrayList(), Unit)
    constructor(text: String) : this((parseJson(text) as? JSONArray ?: throw IllegalArgumentException("JSON")).list, Unit)
    constructor(values: Collection<*>) : this(ArrayList(values), Unit)

    fun put(value: Any?): JSONArray = apply { list.add(value) }
    fun length() = list.size
    fun opt(i: Int): Any? = list.getOrNull(i)
    fun optJSONObject(i: Int) = opt(i) as? JSONObject
    fun optJSONArray(i: Int) = opt(i) as? JSONArray
    fun optString(i: Int, fallback: String = ""): String = opt(i)?.toString() ?: fallback
    fun getJSONObject(i: Int) = list[i] as JSONObject
    override fun toString() = toElement(this).toString()
}

/** Metnin başındaki tek JSON dizisi; arkasında başka yazı olabilir. Yoksa null. */
internal fun leadingJsonArray(text: String): JSONArray? {
    var depth = 0
    var quoted = false
    var i = 0
    while (i < text.length) {
        when (text[i]) {
            '\\' -> i++
            '"' -> quoted = !quoted
            '[' -> if (!quoted) depth++
            ']' -> if (!quoted && --depth == 0) return runCatching { JSONArray(text.substring(0, i + 1)) }.getOrNull()
        }
        i++
    }
    return null
}
