// Licensed under the Open Software License v. 3.0.
using Microsoft.AspNetCore.Builder;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.Hosting.Server;
using Microsoft.AspNetCore.Hosting.Server.Features;
using Microsoft.AspNetCore.Http;
using Microsoft.Extensions.DependencyInjection;
using NUnit.Framework;
using System;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Net.Sockets;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using TS3AudioBot.Web;

namespace TS3ABotUnitTests
{
	[TestFixture]
	public sealed class WebRequestLimitTests
	{
		[Test]
		public async Task ActualKestrelRejectsOverLimitContentLengthBeforeBodyTransfer()
		{
			using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(15));
			// The production listener builder, but only synthetic ephemeral
			// loopback. Two bounded functional requests, no load or large body.
			using var host = WebServer.CreateListenerBuilder(new[] { "http://127.0.0.1" }, 0)
				.Configure(app => app.Run(async ctx =>
				{
					var oneByte = new byte[1];
					var count = await ctx.Request.Body.ReadAsync(oneByte, 0, 1, ctx.RequestAborted);
					await ctx.Response.WriteAsync(count.ToString());
				})).Build();
			try
			{
				await host.StartAsync(timeout.Token);
				var addresses = host.Services.GetRequiredService<IServer>().Features.Get<IServerAddressesFeature>();
				var uri = new Uri(addresses.Addresses.Single());
				Assert.AreEqual("127.0.0.1", uri.Host);
				Assert.Greater(uri.Port, 0);

				using var client = new HttpClient(new HttpClientHandler { UseProxy = false });
				using var body = new ByteArrayContent(new byte[] { 42 });
				using var small = await client.PostAsync(uri, body, timeout.Token);
				Assert.AreEqual(HttpStatusCode.OK, small.StatusCode);
				Assert.AreEqual("1", await small.Content.ReadAsStringAsync());

				using var oversized = new TcpClient(AddressFamily.InterNetwork);
				await oversized.ConnectAsync(IPAddress.Loopback, uri.Port, timeout.Token);
				using var stream = oversized.GetStream();
				// Send only the declared length, not 3 MB of data. Kestrel must
				// reject before accepting the body as part of this real request.
				var header = Encoding.ASCII.GetBytes("POST / HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 3000001\r\nExpect: 100-continue\r\nConnection: close\r\n\r\n");
				await stream.WriteAsync(header, 0, header.Length, timeout.Token);
				using var reader = new StreamReader(stream, Encoding.ASCII, false, 1024, true);
				var line = await reader.ReadLineAsync().WaitAsync(timeout.Token);
				StringAssert.StartsWith("HTTP/1.1 413 ", line);
			}
			finally
			{
				using var stop = new CancellationTokenSource(TimeSpan.FromSeconds(5));
				await host.StopAsync(stop.Token);
			}
		}
	}
}
