// SPDX-License-Identifier: GPL-3.0-or-later
//
// adIRC's API for the scripts (ScriptManager). Run in each script's engine
// before the script, with the bridge to adIRC (never a global) and the global
// object: it makes the globals irc, console, setTimeout, setInterval,
// clearTimeout and clearInterval, and gives back what adIRC calls: dispatch
// (an event), command (a command of the script) and timer.
(function (bridge, global) {
    "use strict"

    const eventTypes = ["message", "notice", "ctcp", "join", "part", "quit", "kick", "nick", "topic", "mode",
                        "invite", "connect", "disconnect", "raw", "unload"]
    const handlers = Object.create(null)  // event type: [handler]
    const commands = Object.create(null)  // lower-case name: handler
    const timers = new Map()              // id: {handler, args, repeat}
    const networks = new Map()            // id: Network

    function parse(json) {
        return json === "" ? null : JSON.parse(json)
    }

    // How console.log writes a value
    function written(value) {
        if (typeof value === "string")
            return value
        if (value instanceof Error)
            return String(value)
        try {
            const json = JSON.stringify(value)
            if (json !== undefined)
                return json
        } catch (e) {
        }
        return String(value)
    }

    // An exception of a handler: adIRC shows it, the other handlers go on
    function report(error) {
        if (error instanceof Error)
            bridge.error(String(error), String(error.stack || ""))
        else
            bridge.error("Uncaught " + written(error), "")
    }

    // A channel or a nick: one word
    function target(value, what) {
        const name = String(value)
        if (name.length === 0 || /[\s,]/.test(name))
            throw new TypeError(what + ": not a channel or a nick: \"" + name + "\"")
        return name
    }

    // A network, by its id; the same object each time
    function network(id) {
        let n = networks.get(id)
        if (!n) {
            n = new Network(id)
            networks.set(id, n)
        }
        return n
    }

    const gone = { name: "", host: "", port: 0, tls: false, nick: "", connected: false, channels: [] }

    class Network {
        constructor(id) {
            Object.defineProperty(this, "id", { value: id, enumerable: true })
            Object.freeze(this)
        }

        info() {
            return parse(bridge.networkInfo(this.id)) || gone
        }

        get name() { return this.info().name }
        get host() { return this.info().host }
        get port() { return this.info().port }
        get tls() { return this.info().tls }
        get nick() { return this.info().nick }
        get connected() { return this.info().connected }
        // The channels joined
        get channels() { return this.info().channels }

        say(to, text) {
            return bridge.say(this.id, target(to, "say"), String(text), "message")
        }
        action(to, text) {
            return bridge.say(this.id, target(to, "action"), String(text), "action")
        }
        notice(to, text) {
            return bridge.say(this.id, target(to, "notice"), String(text), "notice")
        }
        ctcp(to, request, args) {
            const line = String(request).toUpperCase() + (args === undefined || args === "" ? "" : " " + String(args))
            return bridge.send(this.id, "PRIVMSG " + target(to, "ctcp") + " :\x01" + line + "\x01")
        }
        // A line to the server, as it is
        send(line) {
            return bridge.send(this.id, String(line))
        }
        // As if typed in one of its windows: a command (/join #adirc) or a
        // message; the server's console when no window is given
        execute(line, window) {
            return bridge.execute(this.id, window === undefined || window === null ? "" : String(window), String(line))
        }
        join(channel, key) {
            return this.send("JOIN " + target(channel, "join") + (key === undefined || key === "" ? "" : " " + target(key, "join")))
        }
        part(channel, reason) {
            return this.send("PART " + target(channel, "part") + (reason === undefined || reason === "" ? "" : " :" + String(reason)))
        }
        // A line shown in one of its windows, not sent: the server's console
        // when no window is given, or when there is no such window
        print(text, window) {
            return bridge.print(this.id, window === undefined || window === null ? "" : String(window), String(text), false)
        }
        // The members of a channel joined: [{nick, prefix, modes, user, host,
        // account, realName, away}]
        users(channel) {
            return parse(bridge.users(this.id, String(channel))) || []
        }
        isChannel(name) {
            return bridge.isChannel(this.id, String(name))
        }
        toString() {
            return this.name
        }
    }
    Object.freeze(Network.prototype)

    function makeEvent(type, data) {
        const e = Object.assign({ type: type }, data)
        if (data.network !== undefined)
            e.network = network(data.network)
        if (data.time !== undefined)
            e.time = new Date(data.time)
        if (type === "message") {
            // In the channel, or to them in private
            e.reply = text => bridge.say(data.network, data.channel !== "" ? data.channel : data.nick, String(text),
                                         "message")
        } else if (type === "ctcp") {
            // The answer to the request, as a CTCP reply
            e.reply = text => bridge.send(data.network, "NOTICE " + data.nick + " :\x01" + data.command
                                                        + (text === undefined || text === "" ? "" : " " + String(text))
                                                        + "\x01")
        }
        return e
    }

    const storage = Object.freeze({
        get(key, fallback) {
            const json = bridge.storageGet(String(key))
            return json === "" ? fallback : JSON.parse(json)
        },
        set(key, value) {
            if (value === undefined) {
                bridge.storageRemove(String(key))
                return
            }
            const json = JSON.stringify(value)
            if (json === undefined)
                throw new TypeError("irc.storage.set: this value cannot be kept")
            if (!bridge.storageSet(String(key), json))
                throw new RangeError("irc.storage.set: no more room (1 MiB per script)")
        },
        remove(key) {
            bridge.storageRemove(String(key))
        },
        keys() {
            return parse(bridge.storageKeys())
        },
    })

    const irc = Object.freeze({
        // Calls handler(event) for each event of this type
        on(type, handler) {
            type = String(type)
            if (eventTypes.indexOf(type) < 0)
                throw new TypeError("irc.on: there is no event \"" + type + "\" (" + eventTypes.join(", ") + ")")
            if (typeof handler !== "function")
                throw new TypeError("irc.on: the handler is not a function")
            const list = handlers[type] || (handlers[type] = [])
            list.push(handler)
            if (list.length === 1 && type !== "unload")
                bridge.listen(type)
            return handler
        },
        off(type, handler) {
            const list = handlers[String(type)]
            const index = list ? list.indexOf(handler) : -1
            if (index < 0)
                return false
            list.splice(index, 1)
            if (list.length === 0) {
                delete handlers[type]
                if (type !== "unload")
                    bridge.unlisten(type)
            }
            return true
        },
        // Adds /name: handler(event) when it is typed (or run)
        command(name, handler, options) {
            name = String(name).replace(/^\//, "")
            if (!/^[A-Za-z0-9_-]{1,32}$/.test(name))
                throw new TypeError("irc.command: \"" + name + "\" cannot be a command (letters, digits, _ and -)")
            if (typeof handler !== "function")
                throw new TypeError("irc.command: the handler is not a function")
            const usage = options && options.usage !== undefined ? String(options.usage) : ""
            const description = options && options.description !== undefined ? String(options.description) : ""
            const refused = bridge.addCommand(name, usage, description)
            if (refused !== "")
                throw new Error(refused)
            commands[name.toLowerCase()] = handler
        },
        get networks() {
            return parse(bridge.networks()).map(network)
        },
        // A network by its name (or id), null when there is none
        network(name) {
            const wanted = String(name).toLowerCase()
            for (const id of parse(bridge.networks())) {
                const n = network(id)
                if (n.name.toLowerCase() === wanted || id.toLowerCase() === wanted)
                    return n
            }
            return null
        },
        // The window the user is looking at: {network, window ("" the
        // server's console), type ("console", "channel" or "query")}
        get current() {
            const c = parse(bridge.current())
            return c ? Object.freeze({ network: network(c.network), window: c.window, type: c.type }) : null
        },
        // A line in the window the user is looking at, not sent
        print(text) {
            return bridge.print("", "", String(text), false)
        },
        // As if the user typed it in the window they are looking at
        execute(line) {
            return bridge.execute("", "", String(line))
        },
        storage: storage,
        get script() {
            return bridge.scriptName()
        },
        get version() {
            return bridge.version()
        },
    })

    function logger(level) {
        return function () {
            bridge.log(level, Array.prototype.map.call(arguments, written).join(" "))
        }
    }

    function addTimer(handler, ms, args, repeat) {
        if (typeof handler !== "function")
            throw new TypeError((repeat ? "setInterval" : "setTimeout") + ": the handler is not a function")
        const delay = Math.min(Math.max(Number(ms) || 0, 0), 2147483647)
        const id = bridge.addTimer(delay, repeat)
        if (id === 0)
            throw new RangeError((repeat ? "setInterval" : "setTimeout") + ": too many timers (1000 per script)")
        timers.set(id, { handler: handler, args: args, repeat: repeat })
        return id
    }

    function clearTimer(id) {
        if (timers.delete(id))
            bridge.removeTimer(id)
    }

    const globals = {
        irc: irc,
        console: Object.freeze({
            log: logger("log"),
            info: logger("info"),
            debug: logger("debug"),
            warn: logger("warn"),
            error: logger("error"),
        }),
        setTimeout: (handler, ms, ...args) => addTimer(handler, ms, args, false),
        setInterval: (handler, ms, ...args) => addTimer(handler, ms, args, true),
        clearTimeout: clearTimer,
        clearInterval: clearTimer,
    }
    for (const name in globals)
        Object.defineProperty(global, name, { value: globals[name], enumerable: true })
    // No promises: their callbacks would run later, out of the watch kept on
    // the time a script takes (async and await do not exist in this engine)
    delete global.Promise

    return {
        dispatch(type, json) {
            const list = handlers[type]
            if (!list)
                return
            const e = makeEvent(type, JSON.parse(json))
            for (const handler of list.slice()) {
                try {
                    handler(e)
                } catch (error) {
                    report(error)
                }
            }
        },
        command(name, json) {
            const handler = commands[name]
            if (!handler)
                return
            const data = JSON.parse(json)
            const e = {
                type: "command",
                command: name,
                network: network(data.network),
                window: data.window,
                channel: data.channel,
                args: data.args,
                argv: data.args.split(/\s+/).filter(word => word.length > 0),
                // A line in the window where it was typed
                print(text) {
                    return bridge.print(data.network, data.window, String(text), false)
                },
                // A message there: false in the server's console
                reply(text) {
                    return data.window !== "" && bridge.say(data.network, data.window, String(text), "message")
                },
            }
            try {
                handler(e)
            } catch (error) {
                report(error)
            }
        },
        timer(id) {
            const t = timers.get(id)
            if (!t)
                return
            if (!t.repeat)
                timers.delete(id)
            try {
                t.handler.apply(undefined, t.args)
            } catch (error) {
                report(error)
            }
        },
    }
})
