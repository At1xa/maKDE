-- Documentation sources for quire(1). MAK4_RESEARCH names the research
-- directory; it defaults to the checkout's sibling. Pages are named
-- without the mak4- prefix; the work lists are todo pages.
local research = getenv("MAK4_RESEARCH") or "../mak4-research"
docs = research .. "/man"
todo = research .. "/work"
man = "man"
os = "mak4"
prefix = "mak4-"
