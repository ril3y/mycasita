#pragma once
#include <pgmspace.h>

// OpenAPI 3.0 description of the device HTTP API, served at /openapi.json.
static const char OPENAPI_JSON[] PROGMEM = R"JSON({
  "openapi": "3.0.3",
  "info": {
    "title": "MyCasita API",
    "description": "Temperature/humidity logger on a Wemos D1 mini (ESP8266) with a DHT shield. Temperatures are always Celsius; unit conversion is a client concern.",
    "version": "1.3.0"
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
        "summary": "Persistent log: one sample per 5 minutes, 1-2 weeks retained across reboots",
        "operationId": "getLog",
        "responses": {
          "200": {
            "description": "Array of [unix_timestamp, temperature_c, humidity_pct], oldest first",
            "content": {"application/json": {"schema": {
              "type": "array",
              "items": {"$ref": "#/components/schemas/LogEntry"}
            }}}
          }
        }
      }
    },
    "/api/config": {
      "get": {
        "summary": "Device and MQTT configuration (password omitted)",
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
        "description": "Omit or send an empty mqtt password to keep the stored one. Changing name restarts the device (response has reboot:true).",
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
          "400": {"description": "Malformed JSON body"}
        }
      }
    }
  },
  "components": {
    "schemas": {
      "Status": {
        "type": "object",
        "properties": {
          "ok": {"type": "boolean", "description": "Last sensor read succeeded"},
          "temp": {"type": "number", "nullable": true, "description": "Temperature, Celsius"},
          "hum": {"type": "number", "nullable": true, "description": "Relative humidity, percent"},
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
          }
        }
      },
      "History": {
        "type": "object",
        "properties": {
          "interval": {"type": "integer", "description": "Seconds between samples"},
          "temp": {"type": "array", "items": {"type": "number", "nullable": true}, "description": "Celsius, oldest first"},
          "hum": {"type": "array", "items": {"type": "number", "nullable": true}, "description": "Percent, oldest first"}
        }
      },
      "LogEntry": {
        "type": "array",
        "description": "[unix_timestamp, temperature_c, humidity_pct]",
        "items": {"type": "number"},
        "minItems": 3,
        "maxItems": 3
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
          "interval": {"type": "integer", "description": "Publish interval, seconds (5-3600)"}
        }
      },
      "ConfigUpdate": {
        "type": "object",
        "properties": {
          "name": {"type": "string"},
          "enabled": {"type": "boolean"},
          "host": {"type": "string"},
          "port": {"type": "integer"},
          "user": {"type": "string"},
          "pass": {"type": "string", "description": "Empty string keeps the stored password"},
          "topic": {"type": "string"},
          "interval": {"type": "integer"}
        }
      }
    }
  }
})JSON";
