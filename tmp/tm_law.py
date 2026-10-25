"""Analyse tmp/tm_law.txt: where the RGB565 grid makes the posterise LUT the
identity, where it collapses the parity halves, and how the distinct-level count
tracks the shader's colors+1 law."""
rows = {}
for line in open("tm_law.txt"):
    p = line.split()
    if p[0] != "K":
        continue
    c, dq, rid, gid, nr, ng, ralt, galt = map(int, p[1:])
    rows[(c, dq)] = dict(rid=rid, gid=gid, nr=nr, ng=ng, ralt=ralt, galt=galt)

for dq in (0, 256):
    r_id = [c for c in range(1, 256) if rows[(c, dq)]["rid"]]
    g_id = [c for c in range(1, 256) if rows[(c, dq)]["gid"]]
    r_alt = [c for c in range(1, 256) if rows[(c, dq)]["ralt"]]
    g_alt = [c for c in range(1, 256) if rows[(c, dq)]["galt"]]
    print("== dither_q8 = %d ==" % dq)
    print("red  identity at %d of 255 settings: %s" % (len(r_id), r_id))
    print("green identity at %d of 255 settings: %s" % (len(g_id), g_id))
    print("red  halves alternate at %d settings; first non-alternating >=1: %s"
          % (len(r_alt), sorted(set(range(1, 256)) - set(r_alt))))
    print("green halves alternate at %d settings; non-alternating: %s"
          % (len(g_alt), sorted(set(range(1, 256)) - set(g_alt))))

# level-count law at dither 0: expect min(colors+1, 32) / min(colors+1, 64)
bad_r = [(c, rows[(c, 0)]["nr"]) for c in range(1, 256)
         if rows[(c, 0)]["nr"] != min(c + 1, 32)]
bad_g = [(c, rows[(c, 0)]["ng"]) for c in range(1, 256)
         if rows[(c, 0)]["ng"] != min(c + 1, 64)]
print("dither 0 red level-law exceptions (colors, levels): %s" % bad_r)
print("dither 0 green level-law exceptions (colors, levels): %s" % bad_g)

# which settings are a full no-op (both channels identity, halves agree)
noop = [c for c in range(1, 256)
        if rows[(c, 0)]["rid"] and rows[(c, 0)]["gid"] and not rows[(c, 256)]["ralt"]]
print("settings that are a no-op at dither 0 AND kill the red dither: %s" % noop)
noop_any = [c for c in range(1, 256)
            if rows[(c, 0)]["rid"] and rows[(c, 0)]["gid"]]
print("no-op at dither 0 (both channels identity): %s" % noop_any)
both_dead = [c for c in range(1, 256)
             if not rows[(c, 256)]["ralt"] and not rows[(c, 256)]["galt"]]
print("dither invisible on every channel at dq8=256: %s" % both_dead)
