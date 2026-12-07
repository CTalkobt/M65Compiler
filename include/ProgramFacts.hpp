#pragma once
// What ln45 knows of the whole program when it generates an object's code
// from its IR (link-time code generation, #1026; doc/architecture/
// link-time-codegen.md B.6). Plain data, so any tool can include it to show
// it; computing and printing it are the back end's (cc45cg::). Empty until
// stage B3 (the base-page blocks chosen for the link).
struct ProgramFacts {
};
