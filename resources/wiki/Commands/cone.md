# CONE


![CONE command overview](wiki-img:commands/cone.png)
**Command:** `CONE`
**Category overview:** [[Drawing Tools]]

Create a cone solid: CONE <X,Y[,Z]> <base radius> <top radius> <height>

Typed on its own, `CONE` asks for the base point, then the base radius, then the height. A bare
number answers the dimension the prompt names, so `3` then `11` is a base radius of 3 and a height
of 11. The top radius defaults to 0 (a pointed cone); set it with `T <value>` before pressing Enter.

Each size can be clicked or typed. A negative height builds down.

See [[Drawing Tools]] for related tools and workflows.

---

## Related

- [[Drawing Tools]]
- [[Command Reference]]