// C# half of mode `sort`: List<T>.Sort with ties, printed as the surviving order of ids.
static class MiscDump
{
    public static void Sort(StreamWriter output)
    {
        ulong state = 0x2545F4914F6CDD1D;
        int Next(int bound)
        {
            state ^= state << 13;
            state ^= state >> 7;
            state ^= state << 17;
            return (int)(state % (ulong)bound);
        }
        for (var size = 0; size <= 300; size += size < 40 ? 1 : 7)
            foreach (var keys in new[] { 2, 5, 50, 100000 })
            {
                var items = new List<(int Key, int Id)>();
                for (var i = 0; i < size; i++) items.Add((Next(keys), i));
                items.Sort((a, b) => a.Key.CompareTo(b.Key));
                output.Write($"{size} {keys}:");
                foreach (var item in items) output.Write($" {item.Id}");
                output.Write("\n");
            }
    }
}
