"""sync_gap: see test.c."""
TIMEOUT = 400
N = 35


async def peer(ctx):
    p = await ctx.peer()
    room = await p.create_room(invite=[ctx.target], encrypted=True, name="gap test")
    joined = await p.wait_member(room, ctx.target, 180 * ctx.scale)
    ctx.check(joined, "client joined")
    if not joined:
        return
    await p.refresh_devices(ctx.target)
    await p.send(room, "gap start")
    ok = await p.wait_message(room, ctx.target, "gap go", 180 * ctx.scale)
    ctx.check(ok, "client is ready (not syncing)")
    if not ok:
        return
    for i in range(1, N + 1):
        await p.send(room, f"gap {i:02d}")
    await p.send(room, "gap done")
    ok = await p.wait_message(room, ctx.target, "gap ok", 300 * ctx.scale)
    ctx.check(ok, "client got all messages")
    await p.sync(1000)
