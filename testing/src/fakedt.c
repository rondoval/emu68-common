// SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
/*
 * fakedt.c - devicetree.resource as the code under test sees it, serving a
 * device tree blob the program gives it (logic.h).
 *
 * It keeps what a caller can notice of the resource in Emu68's ROM:
 *   - children and properties are listed last one first;
 *   - an empty property is there, with the length 0 and the value NULL;
 *   - a NULL key stands for the root in DT_GetChild(), DT_GetProperty() and
 *     DT_GetParent(), and has no property in DT_FindProperty();
 *   - DT_OpenKey() takes a path's name without its unit address ("/soc" opens
 *     "/soc@107c000000"), and knows no path that does not start with '/';
 *   - DT_CloseKey() does nothing.
 *
 * It is version 2 of the resource unless the program asks for version 1
 * (logic_devicetree_version()). The calls version 2 adds are in fakedtcalls.c.
 *
 * DT_FindPropertyRecursive() is not modelled: the stack does not depend on that
 * call yet, so using it ends the run.
 */

#include <proto/exec.h>
#include <exec/libraries.h>
#include <exec/memory.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <emu68test/logic.h>

#include "fakedt.h"

/* The LVOs modelled, from devicetree_lib.sfd. */
enum DeviceTreeLvo : LONG
{
    LVO_OPEN_KEY = -6,
    LVO_CLOSE_KEY = -12,
    LVO_GET_CHILD = -18,
    LVO_FIND_PROPERTY = -24,
    LVO_GET_PROPERTY = -30,
    LVO_GET_PROP_LEN = -36,
    LVO_GET_PROP_NAME = -42,
    LVO_GET_PROP_VALUE = -48,
    LVO_GET_PARENT = -54,
    LVO_GET_KEY_NAME = -60,
};

#define DEVICETREE_SLOTS 21u /* up to DT_GetPCIInterrupt, -126 */
#define DEVICETREE_CALLS_VERSION 2u /* the first version with the calls after DT_FindPropertyRecursive */

/* The blob's format: the Devicetree Specification v0.4, chapter 5. */
#define FDT_MAGIC 0xd00dfeedu
#define FDT_BEGIN_NODE 1u
#define FDT_END_NODE 2u
#define FDT_PROP 3u
#define FDT_NOP 4u
#define FDT_END 9u
#define FDT_CELL sizeof(ULONG)

/* The part of the blob's header that is read; every field is big-endian. */
struct FdtHeader
{
    ULONG magic;
    ULONG totalSize;     /* of the whole blob, in bytes */
    ULONG structOffset;  /* the structure block's place in the blob */
    ULONG stringsOffset; /* the strings block's */
};

/* A property, and what a property key points to. */
struct TreeProperty
{
    struct TreeProperty *next;
    const char *name;
    const void *value; /* in the blob; NULL for an empty property */
    ULONG length;      /* in bytes */
};

/* A node, and what a key points to. */
struct TreeNode
{
    struct TreeNode *next; /* the next child of the same parent */
    struct TreeNode *parent;
    struct TreeNode *children;
    struct TreeProperty *properties;
    const char *name; /* with its unit address; the root's is "" */
};

/* How far the structure block is read. */
struct Reader
{
    const ULONG *cell;       /* the next one */
    const ULONG *end;        /* past the blob */
    const char *strings;     /* the strings block */
    struct TreeNode *root;   /* NULL until the first node */
    struct TreeNode *inside; /* the node being read, NULL outside the root */
};

static struct TreeNode *root;
static UWORD servedVersion = DEVICETREE_CALLS_VERSION;
static const char resourceName[] = "devicetree.resource";
static const char nullName[] = "(null)"; /* what the resource answers for the name of nothing */

/**
 * read_node() - Take a node's name and hang the node below the one being read.
 * @reader: the reader, behind FDT_BEGIN_NODE.
 *
 * Return: FALSE without memory.
 */
static BOOL read_node(struct Reader *reader)
{
    struct TreeNode *node = AllocVec(sizeof(*node), MEMF_CLEAR);
    if (node == NULL)
        return FALSE;

    node->name = (const char *)reader->cell;
    node->parent = reader->inside;
    if (node->parent != NULL)
    {
        node->next = node->parent->children;
        node->parent->children = node;
    }
    else
        reader->root = node;
    reader->inside = node;
    reader->cell += strlen(node->name) / FDT_CELL + 1; /* the name, its NUL and the padding */
    return TRUE;
}

/**
 * read_property() - Take a property of the node being read.
 * @reader: the reader, behind FDT_PROP.
 *
 * Return: FALSE outside a node or without memory.
 */
static BOOL read_property(struct Reader *reader)
{
    struct TreeProperty *property = reader->inside != NULL ? AllocVec(sizeof(*property), MEMF_CLEAR) : NULL;
    if (property == NULL)
        return FALSE;

    property->length = reader->cell[0];
    property->name = reader->strings + reader->cell[1];
    reader->cell += 2;
    if (property->length != 0)
        property->value = reader->cell;
    reader->cell += (property->length + FDT_CELL - 1) / FDT_CELL;
    property->next = reader->inside->properties;
    reader->inside->properties = property;
    return TRUE;
}

/**
 * end_node() - Leave the node being read.
 * @reader: the reader, behind FDT_END_NODE.
 *
 * Return: FALSE outside a node.
 */
static BOOL end_node(struct Reader *reader)
{
    if (reader->inside == NULL)
        return FALSE;
    reader->inside = reader->inside->parent;
    return TRUE;
}

/**
 * read_tree() - Read the structure block to its end.
 * @reader: the reader, at the block's start.
 *
 * Return: TRUE for one whole tree; FALSE for a damaged block or without memory.
 */
static BOOL read_tree(struct Reader *reader)
{
    BOOL good = TRUE;

    while (good && reader->cell < reader->end)
    {
        switch (*reader->cell++)
        {
        case FDT_BEGIN_NODE:
            good = read_node(reader);
            break;
        case FDT_PROP:
            good = read_property(reader);
            break;
        case FDT_END_NODE:
            good = end_node(reader);
            break;
        case FDT_NOP:
            break;
        case FDT_END:
            return reader->root != NULL && reader->inside == NULL;
        default:
            good = FALSE;
            break;
        }
    }
    return FALSE;
}

/**
 * name_matches() - Whether a path's part names a node.
 * @name: the node's name.
 * @part: the part, not NUL-terminated.
 * @length: its length.
 *
 * Return: TRUE for the whole name, or for the name without its unit address.
 */
static BOOL name_matches(const char *name, const char *part, size_t length)
{
    return strncmp(name, part, length) == 0 && (name[length] == '\0' || name[length] == '@');
}

/**
 * stub_open_key() - DT_OpenKey(): the node a path names.
 * @path: the path from the root.
 *
 * Return: the node, or NULL.
 */
static struct TreeNode *stub_open_key(const char *path asm("a0"))
{
    struct TreeNode *node = root;

    if (*path != '/')
        return NULL;
    if (path[1] == '\0')
        return root;
    while (node != NULL && *path == '/')
    {
        path++;
        size_t length = strcspn(path, "/");
        node = node->children;
        while (node != NULL && !name_matches(node->name, path, length))
            node = node->next;
        path += length;
    }
    return node;
}

/**
 * stub_close_key() - DT_CloseKey(): nothing, as in the resource.
 * @key: the node.
 */
static void stub_close_key(struct TreeNode *key asm("a0"))
{
    (void)key;
}

/**
 * stub_get_child() - DT_GetChild(): the children of a node, one after another.
 * @key: the node, or NULL for the root.
 * @previous: the child before, or NULL for the first.
 *
 * Return: the child, or NULL behind the last.
 */
static struct TreeNode *stub_get_child(struct TreeNode *key asm("a0"), struct TreeNode *previous asm("a1"))
{
    if (previous != NULL)
        return previous->next;
    return key != NULL ? key->children : root->children;
}

/**
 * stub_find_property() - DT_FindProperty(): a node's property by name.
 * @key: the node, or NULL, which has none.
 * @name: the property's name.
 *
 * Return: the property, or NULL.
 */
static struct TreeProperty *stub_find_property(struct TreeNode *key asm("a0"), const char *name asm("a1"))
{
    struct TreeProperty *property = key != NULL ? key->properties : NULL;

    while (property != NULL && strcmp(property->name, name) != 0)
        property = property->next;
    return property;
}

/**
 * stub_get_property() - DT_GetProperty(): the properties of a node, one after another.
 * @key: the node, or NULL for the root.
 * @previous: the property before, or NULL for the first.
 *
 * Return: the property, or NULL behind the last.
 */
static struct TreeProperty *stub_get_property(struct TreeNode *key asm("a0"), struct TreeProperty *previous asm("a1"))
{
    if (previous != NULL)
        return previous->next;
    return key != NULL ? key->properties : root->properties;
}

/**
 * stub_get_prop_len() - DT_GetPropLen(): a property's length.
 * @property: the property, or NULL.
 *
 * Return: the length in bytes, 0 for NULL.
 */
static ULONG stub_get_prop_len(const struct TreeProperty *property asm("a0"))
{
    return property != NULL ? property->length : 0;
}

/**
 * stub_get_prop_name() - DT_GetPropName(): a property's name.
 * @property: the property, or NULL.
 *
 * Return: the name, "(null)" for NULL.
 */
static const char *stub_get_prop_name(const struct TreeProperty *property asm("a0"))
{
    return property != NULL ? property->name : nullName;
}

/**
 * stub_get_prop_value() - DT_GetPropValue(): a property's value.
 * @property: the property, or NULL.
 *
 * Return: the value in the blob, NULL for an empty property and for NULL.
 */
static const void *stub_get_prop_value(const struct TreeProperty *property asm("a0"))
{
    return property != NULL ? property->value : NULL;
}

/**
 * stub_get_parent() - DT_GetParent(): the node above.
 * @key: the node, or NULL.
 *
 * Return: the parent, NULL for the root, and the root for NULL.
 */
static struct TreeNode *stub_get_parent(const struct TreeNode *key asm("a0"))
{
    return key != NULL ? key->parent : root;
}

/**
 * stub_get_key_name() - DT_GetKeyName(): a node's name.
 * @key: the node, or NULL.
 *
 * Return: the name with its unit address, "(null)" for NULL.
 */
static const char *stub_get_key_name(const struct TreeNode *key asm("a0"))
{
    return key != NULL ? key->name : nullName;
}

static const struct FakeFunction treeFunctions[] = {
    {LVO_OPEN_KEY, (APTR)stub_open_key},
    {LVO_CLOSE_KEY, (APTR)stub_close_key},
    {LVO_GET_CHILD, (APTR)stub_get_child},
    {LVO_FIND_PROPERTY, (APTR)stub_find_property},
    {LVO_GET_PROPERTY, (APTR)stub_get_property},
    {LVO_GET_PROP_LEN, (APTR)stub_get_prop_len},
    {LVO_GET_PROP_NAME, (APTR)stub_get_prop_name},
    {LVO_GET_PROP_VALUE, (APTR)stub_get_prop_value},
    {LVO_GET_PARENT, (APTR)stub_get_parent},
    {LVO_GET_KEY_NAME, (APTR)stub_get_key_name},
};

/**
 * logic_devicetree_version() - Choose which version of the resource the program gets.
 * @version: 1, the one in the Emu68 builds before "guest-ranges", or 2.
 *
 * Before the first logic_devicetree(). On version 1 a call that only version 2 has ends the run.
 */
void logic_devicetree_version(UWORD version)
{
    servedVersion = version;
}

/**
 * logic_devicetree() - devicetree.resource serving a blob; a later call changes the blob.
 * @blob: the blob, in memory aligned to a cell; it stays the caller's and in use.
 * @size: the bytes there.
 *
 * The fake exec's OpenResource() finds it from then on.
 *
 * Return: the base, or NULL when @blob is no whole tree (or no memory is left).
 */
struct Library *logic_devicetree(const void *blob, ULONG size)
{
    static struct Library *base;
    const struct FdtHeader *header = blob;

    if (size < sizeof(*header) || header->magic != FDT_MAGIC || header->totalSize > size)
        return NULL;

    struct Reader reader = {
        .cell = (const ULONG *)((const UBYTE *)blob + header->structOffset),
        .end = (const ULONG *)((const UBYTE *)blob + header->totalSize),
        .strings = (const char *)blob + header->stringsOffset,
    };
    if (!read_tree(&reader))
        return NULL;
    root = reader.root;
    if (base == NULL)
    {
        base = fake_library_create(resourceName, DEVICETREE_SLOTS, sizeof(struct Library), NULL,
                                   treeFunctions, LOGIC_COUNT_OF(treeFunctions));
        base->lib_Version = servedVersion;
        if (servedVersion >= DEVICETREE_CALLS_VERSION)
            fake_devicetree_calls(base);
    }
    logic_resource(resourceName, base);
    return base;
}

/**
 * read_file() - Read a whole file.
 * @name: the file.
 * @size: set to its size.
 *
 * Return: its content, never freed; NULL when it cannot be read.
 */
static void *read_file(const char *name, ULONG *size)
{
    FILE *file = fopen(name, "rb");
    if (file == NULL)
        return NULL;

    void *content = NULL;
    fseek(file, 0, SEEK_END);
    long length = ftell(file);
    fseek(file, 0, SEEK_SET);
    if (length > 0)
        content = malloc((size_t)length);
    if (content != NULL && fread(content, 1, (size_t)length, file) != (size_t)length)
        content = NULL;
    fclose(file);
    *size = (ULONG)length;
    return content;
}

/**
 * logic_devicetree_file() - logic_devicetree() with the blob from a file.
 * @name: the file.
 *
 * Return: the base, or NULL when the file is no whole tree.
 */
struct Library *logic_devicetree_file(const char *name)
{
    ULONG size = 0;
    const void *blob = read_file(name, &size);

    return blob != NULL ? logic_devicetree(blob, size) : NULL;
}
