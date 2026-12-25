// Licensed under the Open Software License v. 3.0.
using System;
using NUnit.Framework;
using TSLib.Helper;

namespace TS3ABotUnitTests
{
	[TestFixture]
	public sealed class SpanSplitterLifetimeTests
	{
		[Test]
		public void SlicesCanOutliveTemporarySpanVariablesAndAdvance()
		{
			var splitter = new SpanSplitter<char>();
			ReadOnlySpan<char> line = "one,,three,".AsSpan();
			splitter.First(line, ',');
			ReadOnlySpan<char> first = ReadOnlySpan<char>.Empty;
			{
				var temporary = line;
				first = splitter.Trim(temporary);
			}
			Assert.AreEqual("one", first.ToString());
			line = splitter.Next(line);
			Assert.IsTrue(splitter.HasNext);
			Assert.IsTrue(splitter.Trim(line).IsEmpty);
			line = splitter.Next(line);
			Assert.AreEqual("three", splitter.Trim(line).ToString());
			line = splitter.Next(line);
			Assert.IsFalse(splitter.HasNext);
			Assert.IsTrue(splitter.Trim(line).IsEmpty);
			Assert.AreEqual("one", first.ToString());
		}

		[Test]
		public void MissingDelimiterLeavesOriginalSlice()
		{
			var splitter = new SpanSplitter<char>();
			ReadOnlySpan<char> line = "single".AsSpan();
			splitter.First(line, ',');
			Assert.IsFalse(splitter.HasNext);
			Assert.AreEqual("single", splitter.Trim(line).ToString());
		}
	}
}
