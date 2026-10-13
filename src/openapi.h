#pragma once
#include <pgmspace.h>

// OpenAPI 3.0 description of the device HTTP API, served at /openapi.json.
static const char OPENAPI_JSON[] PROGMEM = R"JSON({
  "openapi": "3.0.3",
  "info": {
    "title": "MyCasita API",
    "description": "Temperature/humidity logger on a Wemos D1 mini (ESP8266) with a DHT11/DHT22 or SHT30 shield, plus outdoor conditions from Open-Meteo and user event annotations. Temperatures and dew points are always Celsius; unit conversion is a client concern. Dew points use the Magnus formula (a=17.62, b=243.12 degC) for both indoor and outdoor values, so the two are directly comparable. Timestamps are unix seconds, UTC.",
    "version": "2.0.0"
  },
  "servers": [{"url": "/"}],
  "paths": {
    "/api/status": {
      "get": {
        "summary": "Current reading and device status",
        "operationId": "getStatus",
        "responses": {
          "200": {
            "description": "Current state",
            "content": {"application/json": {"schema": {"$ref": "#/components/schemas/Status"}}}
          }
        }
      }
    },
    "/api/history": {
      "get": {
        "summary": "Last 3 hours at 1-minute resolution (RAM ring, re-seeded from flash on boot)",
        "operationId": "getHistory",
        "responses": {
          "200": {
            "description": "Fixed-interval series, oldest first, null where no sample",
            "content": {"application/json": {"schema": {"$ref": "#/components/schemas/History"}}}
          }
        }
      }
    },
    "/api/log": {
      "get": {
        "summary": "Persistent log: one sample per 5 minutes, 30-60 days retained across reboots",
        "description": "Without parameters the whole log is returned (can be several hundred kB, streamed). Use since/until to fetch a range.",
        "operationId": "getLog",
        "parameters": [
          {"$ref": "#/components/parameters/since"},
          {"$ref": "#/components/parameters/until"}
        ],
        "responses": {
          "200": {
            "description": "Array of log rows, oldest first",
            "content": {"application/json": {"schema": {
              "type": "array",
              "items": {"$ref": "#/components/schemas/LogEntry"}
            }}}
          },
          "400": {"$ref": "#/components/responses/BadRequest"}
        }
      }
    },
    "/api/config": {
      "get": {
        "summary": "Device, location and MQTT configuration (password omitted)",
        "operationId": "getConfig",
        "responses": {
          "200": {
            "description": "Active configuration",
            "content": {"application/json": {"schema": {"$ref": "#/components/schemas/Config"}}}
          }
        }
      },
      "post": {
        "summary": "Update configuration",
        "description": "Only fields present in the body change; omitted fields keep their current value. Omit or send an empty mqtt password to keep the stored one. lat/lon: a number sets, null clears (outdoor conditions off). Changing name restarts the device (response has reboot:true).",
        "operationId": "setConfig",
        "requestBody": {
          "required": true,
          "content": {"application/json": {"schema": {"$ref": "#/components/schemas/ConfigUpdate"}}}
        },
        "responses": {
          "200": {
            "description": "Saved",
            "content": {"application/json": {"schema": {
              "type": "object",
              "properties": {"ok": {"type": "boolean"}, "reboot": {"type": "boolean"}}
            }}}
          },
          "400": {"$ref": "#/components/responses/BadRequest"}
        }
      }
    },
    "/api/events": {
      "get": {
        "summary": "Event annotations plus automatic sunrise/sunset, sorted by time",
        "description": "User events (kind user) come from flash. When a location is configured, sunrise and sunset events (kind sunrise/sunset, id null) are computed on the fly for that location (NOAA algorithm, -0.833 deg zenith); they are never stored and cannot be edited or deleted. Without since/until they cover the span of the log up to now; any requested range is limited to its last 400 days for sun events. Polar day/night simply yields no sun events.",
        "operationId": "listEvents",
        "parameters": [
          {"$ref": "#/components/parameters/since"},
          {"$ref": "#/components/parameters/until"},
          {"name": "auto", "in": "query", "required": false, "description": "0 = user events only (omit sunrise/sunset)", "schema": {"type": "integer", "enum": [0, 1]}}
        ],
        "responses": {
          "200": {
            "description": "Events in ts order, oldest first",
            "content": {"application/json": {"schema": {
              "type": "array",
              "items": {"$ref": "#/components/schemas/Event"}
            }}}
          },
          "400": {"$ref": "#/components/responses/BadRequest"}
        }
      },
      "post": {
        "summary": "Add an event",
        "description": "ts defaults to the device's current time; if its clock is not NTP-synced yet, ts must be given (503 otherwise). At most 500 events are stored.",
        "operationId": "addEvent",
        "requestBody": {
          "required": true,
          "content": {"application/json": {"schema": {
            "type": "object",
            "required": ["text"],
            "properties": {
              "text": {"$ref": "#/components/schemas/EventText"},
              "ts": {"$ref": "#/components/schemas/EventTs"}
            }
          }}}
        },
        "responses": {
          "201": {
            "description": "Created",
            "content": {"application/json": {"schema": {
              "type": "object",
              "properties": {
                "ok": {"type": "boolean"},
                "id": {"type": "integer", "description": "New event id"},
                "ts": {"type": "integer", "description": "Stored timestamp"}
              }
            }}}
          },
          "400": {"$ref": "#/components/responses/BadRequest"},
          "409": {"description": "Event limit (500) reached", "content": {"application/json": {"schema": {"$ref": "#/components/schemas/Error"}}}},
          "503": {"description": "ts omitted and the device clock is not synced yet", "content": {"application/json": {"schema": {"$ref": "#/components/schemas/Error"}}}},
          "507": {"$ref": "#/components/responses/Full"}
        }
      }
    },
    "/api/events/{id}": {
      "description": "User events only. Sunrise/sunset events have id null, so they can't be addressed here (a non-numeric id is a 400).",
      "parameters": [
        {"name": "id", "in": "path", "required": true, "schema": {"type": "integer", "minimum": 1}}
      ],
      "get": {
        "summary": "One event",
        "operationId": "getEvent",
        "responses": {
          "200": {"description": "The event", "content": {"application/json": {"schema": {"$ref": "#/components/schemas/Event"}}}},
          "400": {"$ref": "#/components/responses/BadRequest"},
          "404": {"$ref": "#/components/responses/NotFound"}
        }
      },
      "put": {
        "summary": "Edit an event's text and/or time",
        "operationId": "updateEvent",
        "requestBody": {
          "required": true,
          "content": {"application/json": {"schema": {
            "type": "object",
            "minProperties": 1,
            "properties": {
              "text": {"$ref": "#/components/schemas/EventText"},
              "ts": {"$ref": "#/components/schemas/EventTs"}
            }
          }}}
        },
        "responses": {
          "200": {"$ref": "#/components/responses/Ok"},
          "400": {"$ref": "#/components/responses/BadRequest"},
          "404": {"$ref": "#/components/responses/NotFound"},
          "507": {"$ref": "#/components/responses/Full"}
        }
      },
      "delete": {
        "summary": "Delete an event (its id is never reused)",
        "operationId": "deleteEvent",
        "responses": {
          "200": {"$ref": "#/components/responses/Ok"},
          "400": {"$ref": "#/components/responses/BadRequest"},
          "404": {"$ref": "#/components/responses/NotFound"},
          "507": {"$ref": "#/components/responses/Full"}
        }
      }
    }
  },
  "components": {
    "parameters": {
      "since": {"name": "since", "in": "query", "required": false, "description": "Only items with ts >= since (unix seconds, inclusive)", "schema": {"type": "integer", "minimum": 0}},
      "until": {"name": "until", "in": "query", "required": false, "description": "Only items with ts <= until (unix seconds, inclusive)", "schema": {"type": "integer", "minimum": 0}}
    },
    "responses": {
      "Ok": {"description": "Done", "content": {"application/json": {"schema": {"type": "object", "properties": {"ok": {"type": "boolean"}}}}}},
      "BadRequest": {"description": "Malformed JSON, parameter or field", "content": {"application/json": {"schema": {"$ref": "#/components/schemas/Error"}}}},
      "NotFound": {"description": "No event with that id", "content": {"application/json": {"schema": {"$ref": "#/components/schemas/Error"}}}},
      "Full": {"description": "Flash filesystem full", "content": {"application/json": {"schema": {"$ref": "#/components/schemas/Error"}}}}
    },
    "schemas": {
      "Error": {
        "type": "object",
        "properties": {"error": {"type": "string", "description": "Human-readable reason"}}
      },
      "Status": {
        "type": "object",
        "properties": {
          "ok": {"type": "boolean", "description": "Last sensor read succeeded"},
          "temp": {"type": "number", "nullable": true, "description": "Temperature, Celsius"},
          "hum": {"type": "number", "nullable": true, "description": "Relative humidity, percent (one decimal)"},
          "dew": {"type": "number", "nullable": true, "description": "Dew point, Celsius (one decimal)"},
          "sensor": {"type": "string", "enum": ["DHT11", "DHT21", "DHT22", "SHT30"], "description": "Sensor this firmware was built for"},
          "rssi": {"type": "integer", "description": "WiFi signal, dBm"},
          "uptime": {"type": "integer", "description": "Seconds since boot"},
          "time": {"type": "integer", "description": "Device unix time (UTC); small values mean NTP not yet synced"},
          "heap": {"type": "integer", "description": "Free heap, bytes"},
          "name": {"type": "string", "description": "Device name"},
          "host": {"type": "string", "description": "mDNS hostname"},
          "version": {"type": "string", "description": "Firmware version"},
          "mqtt": {
            "type": "object",
            "properties": {"enabled": {"type": "boolean"}, "connected": {"type": "boolean"}}
          },
          "outdoor": {"$ref": "#/components/schemas/Outdoor"},
          "fs": {
            "type": "object",
            "description": "Flash filesystem usage",
            "properties": {"total": {"type": "integer", "description": "Bytes"}, "used": {"type": "integer", "description": "Bytes"}}
          }
        }
      },
      "Outdoor": {
        "type": "object",
        "nullable": true,
        "description": "Outdoor conditions at the configured location (Open-Meteo, fetched every 15 min). null when no location is set or the last successful fetch is older than 60 min.",
        "properties": {
          "temp": {"type": "number", "description": "Celsius"},
          "hum": {"type": "number", "description": "Relative humidity, percent"},
          "dew": {"type": "number", "nullable": true, "description": "Dew point, Celsius (computed from temp/hum with the same formula as indoor)"},
          "age_s": {"type": "integer", "description": "Seconds since the values were fetched"},
          "place": {"type": "string", "description": "Location label from config"}
        }
      },
      "History": {
        "type": "object",
        "properties": {
          "interval": {"type": "integer", "description": "Seconds between samples"},
          "temp": {"type": "array", "items": {"type": "number", "nullable": true}, "description": "Celsius, oldest first"},
          "hum": {"type": "array", "items": {"type": "number", "nullable": true}, "description": "Percent, oldest first"},
          "dew": {"type": "array", "items": {"type": "number", "nullable": true}, "description": "Dew point, Celsius, oldest first"}
        }
      },
      "LogEntry": {
        "type": "array",
        "description": "[unix_timestamp, temperature_c, humidity_pct, dew_point_c, outdoor_temperature_c, outdoor_humidity_pct, outdoor_dew_point_c]. Index 0 is an integer; 1-6 are numbers or null when missing (outdoor is null for samples taken without a location or with stale outdoor data, and for everything logged by firmware before 2.0.0). Firmware 1.x returned only indexes 0-2, which keep their meaning.",
        "items": {"type": "number", "nullable": true},
        "minItems": 3,
        "maxItems": 7
      },
      "Event": {
        "type": "object",
        "properties": {
          "id": {"type": "integer", "nullable": true, "description": "User events: monotonic, never reused. null for sunrise/sunset"},
          "ts": {"type": "integer", "description": "Unix time, UTC"},
          "kind": {"type": "string", "enum": ["user", "sunrise", "sunset"], "description": "user = stored annotation; sunrise/sunset = computed for the configured location"},
          "text": {"type": "string", "description": "UTF-8, 1-100 bytes (\"Sunrise\"/\"Sunset\" for sun events)"}
        }
      },
      "EventText": {
        "type": "string",
        "minLength": 1,
        "description": "UTF-8, at most 100 bytes after trimming; control characters become spaces"
      },
      "EventTs": {
        "type": "integer",
        "minimum": 1600000000,
        "maximum": 4294967295,
        "description": "Unix time, UTC"
      },
      "Config": {
        "type": "object",
        "properties": {
          "name": {"type": "string", "description": "Device name (hostname-safe)"},
          "enabled": {"type": "boolean", "description": "MQTT publishing enabled"},
          "host": {"type": "string", "description": "MQTT broker host"},
          "port": {"type": "integer"},
          "user": {"type": "string"},
          "hasPass": {"type": "boolean", "description": "An MQTT password is stored"},
          "topic": {"type": "string", "description": "MQTT base topic"},
          "interval": {"type": "integer", "description": "Publish interval, seconds (5-3600)"},
          "lat": {"type": "number", "nullable": true, "description": "Latitude for outdoor conditions; null = disabled"},
          "lon": {"type": "number", "nullable": true, "description": "Longitude for outdoor conditions; null = disabled"},
          "place": {"type": "string", "description": "Location label (max 48 bytes)"}
        }
      },
      "ConfigUpdate": {
        "type": "object",
        "description": "Any subset of fields; omitted fields are unchanged.",
        "properties": {
          "name": {"type": "string"},
          "enabled": {"type": "boolean"},
          "host": {"type": "string"},
          "port": {"type": "integer"},
          "user": {"type": "string"},
          "pass": {"type": "string", "description": "Empty string keeps the stored password"},
          "topic": {"type": "string"},
          "interval": {"type": "integer"},
          "lat": {"type": "number", "nullable": true, "minimum": -90, "maximum": 90, "description": "null clears the location"},
          "lon": {"type": "number", "nullable": true, "minimum": -180, "maximum": 180, "description": "null clears the location"},
          "place": {"type": "string", "maxLength": 48}
        }
      }
    }
  }
})JSON";
